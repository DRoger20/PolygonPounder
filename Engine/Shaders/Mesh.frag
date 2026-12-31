#version 450
#extension GL_GOOGLE_include_directive : require

#include "Coverage.glsl"
#include "Object.glsl"
#include "Sampling.glsl"
#include "View.glsl"

// Set 1 is the material: texture slots 0-5 -> bindings 16-21, sampler slot 0 -> binding 32 (see
// Graphics/BindingConventions.h). Base colour and emissive are sRGB colours; the others are read as linear data.
layout(set = 1, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 1, binding = 17) uniform texture2D NormalTexture;
layout(set = 1, binding = 18) uniform texture2D MetallicTexture;
layout(set = 1, binding = 19) uniform texture2D RoughnessTexture;
layout(set = 1, binding = 20) uniform texture2D MaterialOcclusionTexture;
layout(set = 1, binding = 21) uniform texture2D EmissiveTexture;
layout(set = 1, binding = 32) uniform sampler MaterialSampler;
// Set 0 is the view. Environment slot 1 -> binding 17, sampler slot 1 -> binding 33. Equirectangular, prefiltered by roughness per mip.
layout(set = 0, binding = 17) uniform texture2D EnvironmentTexture;
layout(set = 0, binding = 33) uniform sampler EnvironmentSampler;
// Shadow map slot 2 -> binding 18 (depth, 0..1 along the light, a layer per cascade), sampler slot 2 -> binding 34
// (nearest, clamped).
layout(set = 0, binding = 18) uniform texture2DArray ShadowTexture;
layout(set = 0, binding = 34) uniform sampler ShadowSampler;
#include "LocalLights.glsl"
// Ambient occlusion slot 3 -> binding 19 (visibility, 1 = open), read with the nearest sampler above.
layout(set = 0, binding = 19) uniform texture2D OcclusionTexture;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) centroid in vec2 InUV; // see Alpha.glsl
// On the surface also where a triangle covers only a part of a pixel, whose middle may be behind the next wall.
layout(location = 2) centroid in vec3 InWorldPosition;
layout(location = 3) in vec4 InWorldTangent;
layout(location = 4) flat in uint InObject;
layout(location = 0) out vec4 OutColor;

const float PI = 3.14159265359;

// GGX / Trowbridge-Reitz normal distribution.
float DistributionGGX(float NdotH, float Alpha)
{
	const float A2 = Alpha * Alpha;
	const float D = NdotH * NdotH * (A2 - 1.0) + 1.0;
	return A2 / (PI * D * D);
}

// Height-correlated-ish Smith visibility using Schlick-GGX per term.
float GeometrySmith(float NdotV, float NdotL, float Roughness)
{
	const float K = (Roughness + 1.0) * (Roughness + 1.0) / 8.0;
	const float GV = NdotV / (NdotV * (1.0 - K) + K);
	const float GL = NdotL / (NdotL * (1.0 - K) + K);
	return GV * GL;
}

// What light meets at a point of a surface.
struct FSurface
{
	vec3 N;
	vec3 V; // to the camera
	float NdotV;
	vec3 Albedo;
	vec3 F0;
	float Metallic;
	float Roughness;
};

// How much of the light from L gets to the camera. Towards is where the light that is reflected as by a mirror comes
// from, which is another place than L on a light source of some size, and Spread, up to 1, how much less bright that is
// for being spread over more of the surface.
vec3 ShadeLight(FSurface Surface, vec3 L, vec3 Towards, float Spread)
{
	const vec3 H = normalize(Surface.V + Towards);
	const float NdotL = max(dot(Surface.N, L), 0.0);
	const float NdotH = max(dot(Surface.N, H), 0.0);
	const float VdotH = max(dot(Surface.V, H), 0.0);
	const vec3 F = Surface.F0 + (1.0 - Surface.F0) * pow(1.0 - VdotH, 5.0);
	const float D = DistributionGGX(NdotH, Surface.Roughness * Surface.Roughness) * Spread;
	const float G = GeometrySmith(Surface.NdotV, NdotL, Surface.Roughness);
	const vec3 Specular = D * G * F / max(4.0 * Surface.NdotV * NdotL, 1e-4);
	// Diffuse keeps the legacy (un-divided by pi) radiometric scale so that light intensity 1 means "full albedo".
	const vec3 Diffuse = Surface.Albedo * (1.0 - Surface.Metallic) * (1.0 - F);
	return (Diffuse + Specular * PI) * NdotL;
}

vec3 EvaluateSH(vec3 N)
{
	return View.SH[0].rgb
		+ View.SH[1].rgb * N.y + View.SH[2].rgb * N.z + View.SH[3].rgb * N.x
		+ View.SH[4].rgb * (N.x * N.y) + View.SH[5].rgb * (N.y * N.z)
		+ View.SH[6].rgb * (3.0 * N.z * N.z - 1.0) + View.SH[7].rgb * (N.x * N.z)
		+ View.SH[8].rgb * (N.x * N.x - N.y * N.y);
}

vec2 DirectionToEquirectUV(vec3 D)
{
	return vec2(atan(D.x, -D.z) / (2.0 * PI) + 0.5, acos(clamp(D.y, -1.0, 1.0)) / PI);
}

// Karis' analytic fit of the split sum environment BRDF, avoiding a lookup texture.
vec2 EnvironmentBRDF(float NdotV, float Roughness)
{
	const vec4 C0 = vec4(-1.0, -0.0275, -0.572, 0.022);
	const vec4 C1 = vec4(1.0, 0.0425, 1.04, -0.04);
	const vec4 R = Roughness * C0 + C1;
	const float A004 = min(R.x * R.x, exp2(-9.28 * NdotV)) * R.x + R.y;
	return vec2(-1.04, 1.04) * A004 + R.zw;
}

// How much of the shadow map around UV is no nearer to the light than Depth: 0 or 1 for each of the four closest texels,
// mixed by how close they are.
float SampleLit(int Cascade, vec2 UV, float Depth)
{
	const vec4 Lit = step(vec4(Depth), textureGather(sampler2DArray(ShadowTexture, ShadowSampler), vec3(UV, Cascade)));
	const vec2 Between = fract(UV / View.ShadowParams2.x - 0.5);
	return mix(mix(Lit.w, Lit.z, Between.x), mix(Lit.x, Lit.y, Between.x), Between.y);
}

// Percentage closer soft shadows in one cascade: a blocker search estimates the penumbra width from the distance between
// the receiver and its occluders, then a PCF kernel of that width filters the shadow map. Lengths are in metres:
// Receiver is how far behind the beginning of the map the surface is, and Slope how much farther it gets per metre
// along light space x and y. Wide kernels need that, or a surface would shadow itself. Direction is where in their
// circles the kernels start.
float FilterShadow(int Cascade, vec2 UV, float Receiver, vec2 Slope, float SearchRadius, vec2 Direction)
{
	const float Range = View.ShadowRanges[Cascade];
	const float Texel = View.ShadowParams2.x / View.ShadowCascades[Cascade].z;
	const float RadiusPerDistance = 0.5 * View.ShadowParams.w;
	// NVRHI flips the viewport, so +Y in light space is towards the top row (v = 0) of the shadow map.
	const vec2 ToUV = vec2(View.ShadowCascades[Cascade].z, -View.ShadowCascades[Cascade].z);

	const int NumSearchTaps = 16;
	float BlockerSum = 0.0;
	float BlockerCount = 0.0;
	vec2 Turned = Direction;
	for (int Index = 0; Index < NumSearchTaps; ++Index)
	{
		// Most of them are near the middle, so that what is close to the surface is found however far the search reaches.
		const float Part = (float(Index) + 0.5) / float(NumSearchTaps);
		const float Radius = SearchRadius * Part * Part;
		const vec2 Offset = Turned * Radius;
		const float Depth =
			textureLod(sampler2DArray(ShadowTexture, ShadowSampler), vec3(UV + Offset * ToUV, Cascade), 0.0).r * Range;
		const float Distance = min(Receiver + dot(Slope, Offset), Range) - Depth;
		// Seen from the surface, what is farther out than that is beside the light source, not in front of it.
		if (Distance > 0.0 && Radius <= max(Distance * RadiusPerDistance, 2.0 * Texel))
		{
			BlockerSum += Distance;
			BlockerCount += 1.0;
		}
		Turned = GoldenTurn * Turned;
	}
	if (BlockerCount < 0.5)
	{
		return 1.0;
	}

	// The penumbra is as wide as the light source looks over the distance to the blockers.
	const float FilterRadius = clamp(BlockerSum / BlockerCount * RadiusPerDistance, Texel, SearchRadius);
	const int NumFilterTaps = 32;
	float Lit = 0.0;
	Turned = Direction;
	for (int Index = 0; Index < NumFilterTaps; ++Index)
	{
		const vec2 Offset = Turned * (FilterRadius * sqrt((float(Index) + 0.5) / float(NumFilterTaps)));
		Lit += SampleLit(Cascade, UV + Offset * ToUV, min((Receiver + dot(Slope, Offset)) / Range, 1.0));
		Turned = GoldenTurn * Turned;
	}
	return Lit / float(NumFilterTaps);
}

// How much of the directional light reaches a point, from the finest cascade that has it. DX and DY are how the point
// changes from pixel to pixel.
float ComputeShadow(vec3 WorldPosition, vec3 DX, vec3 DY, vec3 N, vec3 L)
{
	const int NumCascades = int(View.ShadowParams.x);
	const float Fade = clamp((1.0 / gl_FragCoord.w - View.ShadowParams2.y) * View.ShadowParams2.z, 0.0, 1.0);
	if (NumCascades == 0 || Objects[InObject].Material.z < 0.5 || Fade >= 1.0)
	{
		return 1.0;
	}

	const mat3 Rotation = mat3(View.WorldToLight);
	const vec3 Position = (View.WorldToLight * vec4(WorldPosition, 1.0)).xyz;
	const vec3 LightN = Rotation * N;
	const float NdotL = clamp(dot(N, L), 0.0, 1.0);
	const float SinTheta = sqrt(1.0 - NdotL * NdotL);

	// Depth changes linearly across the surface's plane.
	const vec3 LightDX = Rotation * DX;
	const vec3 LightDY = Rotation * DY;
	const float Determinant = LightDX.x * LightDY.y - LightDX.y * LightDY.x;
	vec2 Slope = vec2(0.0);
	if (abs(Determinant) > 1e-20)
	{
		Slope = vec2(LightDX.z * LightDY.y - LightDY.z * LightDX.y, LightDY.z * LightDX.x - LightDX.z * LightDY.x) / Determinant;
		const float SlopeLength = length(Slope);
		if (SlopeLength > 8.0)
		{
			Slope *= 8.0 / SlopeLength;
		}
	}

	const float Angle = InterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
	const vec2 Direction = vec2(cos(Angle), sin(Angle));

	float Shadow = 0.0;
	float Remaining = 1.0;
	for (int Index = 0; Index < NumCascades && Remaining > 0.0; ++Index)
	{
		const vec4 Cascade = View.ShadowCascades[Index];
		const float Texel = View.ShadowParams2.x / Cascade.z;
		// Off the surface, by more the finer the light grazes it, so that it does not shadow itself.
		const vec3 Moved = Position + LightN * (View.ShadowParams.z * Texel * SinTheta);
		const float Receiver =
			Moved.z - Cascade.w - View.ShadowParams.y - Texel * min(SinTheta / max(NdotL, 0.05), 8.0);
		const vec2 UV = vec2(Moved.x - Cascade.x, Cascade.y - Moved.y) * Cascade.z + 0.5;
		const float SearchRadius =
			clamp(0.5 * View.ShadowParams.w * max(Receiver, 0.0), 2.0 * Texel, 0.1 / Cascade.z);

		// The kernels must not reach over the edges, or behind what the map holds. Before that, over a twentieth of the
		// width, the next cascade takes over little by little, since it is less sharp. The last one is used up to its end.
		const float Range = View.ShadowRanges[Index];
		const float ToEdge = min(min(UV.x, 1.0 - UV.x), min(UV.y, 1.0 - UV.y)) / Cascade.z;
		const float Room = min(ToEdge - SearchRadius, Range - Receiver - length(Slope) * SearchRadius);
		const float Weight = Index == NumCascades - 1 ? (ToEdge >= 0.0 && Receiver <= Range ? 1.0 : 0.0)
													  : clamp(Room * Cascade.z * 20.0, 0.0, 1.0);
		if (Weight > 0.0)
		{
			Shadow += Remaining * Weight * FilterShadow(Index, UV, Receiver, Slope, SearchRadius, Direction);
			Remaining *= 1.0 - Weight;
		}
	}
	return mix(Shadow + Remaining, 1.0, Fade);
}

// The shading normal: the surface's, bent by the normal map (tangent space, green up the texture) when there is one.
vec3 GetShadingNormal(vec3 SurfaceNormal)
{
	const float NormalScale = Objects[InObject].Material.w;
	if (NormalScale <= 0.0)
	{
		return SurfaceNormal;
	}
	const vec3 Along = InWorldTangent.xyz - SurfaceNormal * dot(SurfaceNormal, InWorldTangent.xyz);
	if (dot(Along, Along) < 1e-12)
	{
		return SurfaceNormal;
	}
	const vec3 T = normalize(Along);
	const vec3 B = cross(SurfaceNormal, T) * (InWorldTangent.w < 0.0 ? -1.0 : 1.0);
	vec3 Mapped = texture(sampler2D(NormalTexture, MaterialSampler), InUV).xyz * 2.0 - 1.0;
	Mapped.xy *= NormalScale;
	const vec3 Bent = mat3(T, B, SurfaceNormal) * Mapped;
	return dot(Bent, Bent) > 1e-12 ? normalize(Bent) : SurfaceNormal;
}

// The light of all point and spot lights around.
vec3 ShadeLocalLights(FSurface Surface, vec3 SurfaceNormal, vec3 PositionDX, vec3 PositionDY)
{
	const uvec2 Lights = GetClusterLights();
	const float Angle = InterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
	const vec2 Turn = vec2(cos(Angle), sin(Angle));
	const vec3 Reflected = reflect(-Surface.V, Surface.N);
	const float Alpha = Surface.Roughness * Surface.Roughness;
	const bool bReceivesShadows = Objects[InObject].Material.z >= 0.5;
	vec3 Sum = vec3(0.0);
	for (uint Index = 0u; Index < Lights.y; ++Index)
	{
		const uint Light = ClusterLights[Lights.x + Index];
		const vec3 ToLight = LocalLights[Light].Position - InWorldPosition;
		const float Distance = max(length(ToLight), 1e-4);
		const vec3 L = ToLight / Distance;
		const float Attenuation = dot(Surface.N, L) > 0.0 ? GetAttenuation(Light, Distance, L) : 0.0;
		if (Attenuation <= 0.0)
		{
			continue;
		}
		const float Shadow =
			bReceivesShadows ? ComputeLightShadow(Light, InWorldPosition, PositionDX, PositionDY, SurfaceNormal, Turn) : 1.0;
		if (Shadow <= 0.0)
		{
			continue;
		}
		// A mirror shows the whole ball that shines, so its reflection is of the point of it that is closest to the way
		// the reflected light came (Karis' representative point), and the highlight is as much larger.
		const float SourceRadius = LocalLights[Light].SourceRadius;
		const vec3 ToRay = dot(ToLight, Reflected) * Reflected - ToLight;
		const vec3 Closest = ToLight + ToRay * clamp(SourceRadius / max(length(ToRay), 1e-4), 0.0, 1.0);
		const vec3 Towards = dot(Closest, Closest) > 1e-8 ? normalize(Closest) : L;
		const float Wider = Alpha / clamp(Alpha + SourceRadius / (3.0 * Distance), 0.0, 1.0);
		Sum += ShadeLight(Surface, L, Towards, Wider * Wider) * LocalLights[Light].Color * (Attenuation * Shadow);
	}
	return Sum;
}

// The channel a map's value is in (see FObject::Flags).
float GetMapValue(vec4 Texel, uint Shift)
{
	return Texel[(Objects[InObject].Flags >> Shift) & 3u];
}

void main()
{
	// The back of a double sided surface is the same surface seen from behind, so its normals, bumps included, point
	// the other way. Single sided ones only ever show their front.
	const float Side = gl_FrontFacing ? 1.0 : -1.0;
	const vec3 FrontNormal = normalize(InWorldNormal);
	const vec3 SurfaceNormal = FrontNormal * Side;
	const vec3 N = GetShadingNormal(FrontNormal) * Side;
	const vec3 V = normalize(View.CameraPosition.xyz - InWorldPosition);
	const vec3 L = -normalize(View.LightDirection.xyz);

	const float MetallicMap = GetMapValue(texture(sampler2D(MetallicTexture, MaterialSampler), InUV), 0u);
	const float Metallic = clamp(Objects[InObject].Material.x * MetallicMap, 0.0, 1.0);
	const float RoughnessMap = GetMapValue(texture(sampler2D(RoughnessTexture, MaterialSampler), InUV), 2u);
	const float Roughness = clamp(Objects[InObject].Material.y * RoughnessMap, 0.04, 1.0);
	const float NdotV = max(dot(N, V), 1e-4);

	const vec4 Albedo = Objects[InObject].BaseColor * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV);
	const vec3 F0 = mix(vec3(0.04), Albedo.rgb, Metallic);
	const FSurface Surface = FSurface(N, V, NdotV, Albedo.rgb, F0, Metallic, Roughness);

	// The shadow map's biases follow the surface itself, not the bumps a normal map adds.
	const vec3 PositionDX = dFdx(InWorldPosition);
	const vec3 PositionDY = dFdy(InWorldPosition);
	const float Shadow =
		dot(N, L) > 0.0 ? ComputeShadow(InWorldPosition, PositionDX, PositionDY, SurfaceNormal, L) : 1.0;
	vec3 Direct = ShadeLight(Surface, L, L, 1.0) * View.LightColor.rgb * Shadow;
	Direct += ShadeLocalLights(Surface, SurfaceNormal, PositionDX, PositionDY);
	float Occlusion = GetMapValue(texture(sampler2D(MaterialOcclusionTexture, MaterialSampler), InUV), 4u);
	// Screen space occlusion is that of the solid surfaces, which are behind a blended one.
	const bool bBlended = (Objects[InObject].Flags & BlendedFlag) != 0u;
	if (View.ScreenParams.z > 0.5 && !bBlended)
	{
		Occlusion *= texture(sampler2D(OcclusionTexture, ShadowSampler), gl_FragCoord.xy * View.ScreenParams.xy).r;
	}
	// Multi-bounce approximation (Jimenez et al.): light bouncing between nearby surfaces brightens occluded
	// regions of bright materials, so occlusion darkens them less than a plain multiply.
	const vec3 DiffuseColor = Albedo.rgb * (1.0 - Metallic);
	const vec3 MultiBounceA = 2.0404 * DiffuseColor - 0.3324;
	const vec3 MultiBounceB = -4.7951 * DiffuseColor + 0.6417;
	const vec3 MultiBounceC = 2.7552 * DiffuseColor + 0.6903;
	const vec3 DiffuseOcclusion = max(vec3(Occlusion), ((Occlusion * MultiBounceA + MultiBounceB) * Occlusion + MultiBounceC) * Occlusion);

	vec3 Ambient = DiffuseColor * View.AmbientColor.rgb * DiffuseOcclusion;
	if (View.EnvironmentParams.z > 0.5)
	{
		const float Intensity = View.EnvironmentParams.x;
		const vec3 Irradiance = max(EvaluateSH(N), vec3(0.0)) * Intensity;
		const vec3 R = reflect(-V, N);
		const vec3 Prefiltered =
			textureLod(sampler2D(EnvironmentTexture, EnvironmentSampler), DirectionToEquirectUV(R), Roughness * View.EnvironmentParams.y).rgb
			* Intensity;
		const vec2 Brdf = EnvironmentBRDF(NdotV, Roughness);
		// Specular occlusion (Lagarde): a reflection is only blocked where both the cone of the lobe and the
		// occluders overlap, which depends on view angle and roughness.
		const float SpecularOcclusion = clamp(pow(NdotV + Occlusion, exp2(-16.0 * Roughness - 1.0)) - 1.0 + Occlusion, 0.0, 1.0);
		Ambient += DiffuseColor * Irradiance * DiffuseOcclusion + Prefiltered * (F0 * Brdf.x + Brdf.y) * SpecularOcclusion;
	}
	const vec3 Emitted = Objects[InObject].Emissive * texture(sampler2D(EmissiveTexture, MaterialSampler), InUV).rgb;
	// The image has no room for more than this, and what is infinitely bright would be black in the end.
	const vec3 Color = min(Ambient + Direct + Emitted, vec3(65000.0));
	OutColor = vec4(Color, bBlended ? clamp(Albedo.a, 0.0, 1.0) : 1.0);
	gl_SampleMask[0] = bBlended ? 0xFF : GetCoverage(Albedo.a, Objects[InObject].AlphaCutoff);
}
