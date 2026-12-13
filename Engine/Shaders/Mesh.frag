#version 450

layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection;
	vec4 LightColor;
	vec4 AmbientColor;
	vec4 CameraPosition;
	mat4 InverseViewProjection;
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound
	vec4 SH[9];             // cosine convolved radiance, already divided by pi
	mat4 LightViewProjection;
	vec4 ShadowParams;  // x: 1 when shadows are active, y: depth bias (0..1 depth units), z: normal offset in texels, w: tan(source angle)
	vec4 ShadowParams2; // x: 1 / shadow map size, y: light depth range in world units
	vec4 ScreenParams;  // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec2 UVScale;
	uint Flags;       // bits 0-5: the channels of the metallic, roughness and occlusion maps, 2 bits each; bit 6: blended
	uint Id;          // picking only (see Pick.frag)
	vec4 Material;    // x: metallic, y: roughness, z: 1 when the surface receives shadows, w: normal scale (0: no normal map)
	vec4 Emissive;    // rgb: emitted light (colour * intensity), w: the alpha below which the surface is absent
} Object;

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
// Shadow map slot 2 -> binding 18 (depth, 0..1 along the light), sampler slot 2 -> binding 34 (nearest, clamped).
layout(set = 0, binding = 18) uniform texture2D ShadowTexture;
layout(set = 0, binding = 34) uniform sampler ShadowSampler;
// Ambient occlusion slot 3 -> binding 19 (visibility, 1 = open), read with the nearest sampler above.
layout(set = 0, binding = 19) uniform texture2D OcclusionTexture;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) in vec2 InUV;
layout(location = 2) in vec3 InWorldPosition;
layout(location = 3) in vec4 InWorldTangent;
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

const vec2 PoissonDisk[16] = vec2[](
	vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.094184101, -0.92938870),
	vec2(0.34495938, 0.29387760), vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
	vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379), vec2(0.44323325, -0.97511554),
	vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
	vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367),
	vec2(0.14383161, -0.14100790));

float InterleavedGradientNoise(vec2 Position)
{
	return fract(52.9829189 * fract(dot(Position, vec2(0.06711056, 0.00583715))));
}

// Percentage closer soft shadows: a blocker search estimates the penumbra width from the distance between the
// receiver and its occluders, then a PCF kernel of that width filters the shadow map.
float ComputeShadow(vec3 WorldPosition, vec3 N, vec3 L)
{
	if (View.ShadowParams.x < 0.5 || Object.Material.z < 0.5)
	{
		return 1.0;
	}

	const float NdotL = clamp(dot(N, L), 0.0, 1.0);
	const float SinTheta = sqrt(1.0 - NdotL * NdotL);
	const float TexelUV = View.ShadowParams2.x;
	const float TexelWorld = View.ShadowParams2.y * TexelUV;

	const vec3 Offset = N * (View.ShadowParams.z * TexelWorld * SinTheta);
	const vec4 LightSpace = View.LightViewProjection * vec4(WorldPosition + Offset, 1.0);
	// NVRHI flips the viewport, so +Y in light clip space is the top row (v = 0) of the shadow map.
	const vec2 UV = vec2(LightSpace.x * 0.5 + 0.5, 0.5 - LightSpace.y * 0.5);
	if (UV.x < 0.0 || UV.x > 1.0 || UV.y < 0.0 || UV.y > 1.0 || LightSpace.z > 1.0)
	{
		return 1.0;
	}

	const float SlopeBias = TexelUV * min(SinTheta / max(NdotL, 0.05), 8.0);
	const float Receiver = LightSpace.z - View.ShadowParams.y - SlopeBias;
	const float TanAngle = View.ShadowParams.w;

	// Receiver plane depth bias: depth changes linearly across the receiver's plane, so wide kernel taps must be
	// compared against the receiver depth at their own offset or the surface shadows itself.
	const vec3 DX = dFdx(vec3(UV, LightSpace.z));
	const vec3 DY = dFdy(vec3(UV, LightSpace.z));
	const float Determinant = DX.x * DY.y - DX.y * DY.x;
	vec2 DepthGradient = vec2(0.0);
	if (abs(Determinant) > 1e-14)
	{
		DepthGradient = vec2(DX.z * DY.y - DY.z * DX.y, DY.z * DX.x - DX.z * DY.x) / Determinant;
		const float GradientLength = length(DepthGradient);
		if (GradientLength > 8.0)
		{
			DepthGradient *= 8.0 / GradientLength;
		}
	}

	const float Angle = InterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
	const vec2 Rotation = vec2(cos(Angle), sin(Angle));
	const mat2 Rotate = mat2(Rotation.x, Rotation.y, -Rotation.y, Rotation.x);

	// Blocker search.
	const float SearchRadius = clamp(0.5 * TanAngle * max(Receiver, 0.0), 2.0 * TexelUV, 0.1);
	float BlockerSum = 0.0;
	float BlockerCount = 0.0;
	for (int Index = 0; Index < 16; ++Index)
	{
		const vec2 SampleOffset = Rotate * PoissonDisk[Index] * SearchRadius;
		const float Depth = texture(sampler2D(ShadowTexture, ShadowSampler), UV + SampleOffset).r;
		if (Depth < Receiver + dot(DepthGradient, SampleOffset))
		{
			BlockerSum += Depth;
			BlockerCount += 1.0;
		}
	}
	if (BlockerCount < 0.5)
	{
		return 1.0;
	}

	// Penumbra width in shadow map UV units: world width = (receiver - blocker) depth range * tan(angle).
	const float PenumbraUV = (Receiver - BlockerSum / BlockerCount) * TanAngle;
	const float FilterRadius = clamp(0.5 * PenumbraUV, TexelUV, 0.1);

	float Lit = 0.0;
	for (int Index = 0; Index < 16; ++Index)
	{
		const vec2 Disk = PoissonDisk[Index];
		const vec2 OffsetA = Rotate * Disk * FilterRadius;
		// A second, rotated copy of the kernel doubles the taps without a second table.
		const vec2 OffsetB = Rotate * vec2(-Disk.y, Disk.x) * (FilterRadius * 0.5);
		Lit += texture(sampler2D(ShadowTexture, ShadowSampler), UV + OffsetA).r >= Receiver + dot(DepthGradient, OffsetA) ? 1.0 : 0.0;
		Lit += texture(sampler2D(ShadowTexture, ShadowSampler), UV + OffsetB).r >= Receiver + dot(DepthGradient, OffsetB) ? 1.0 : 0.0;
	}
	return Lit / 32.0;
}

// The shading normal: the surface's, bent by the normal map (tangent space, green up the texture) when there is one.
vec3 GetShadingNormal(vec3 SurfaceNormal)
{
	const float NormalScale = Object.Material.w;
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

// The channel a map's value is in (see Object.Flags).
float GetMapValue(vec4 Texel, uint Shift)
{
	return Texel[(Object.Flags >> Shift) & 3u];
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
	const vec3 H = normalize(V + L);

	const float MetallicMap = GetMapValue(texture(sampler2D(MetallicTexture, MaterialSampler), InUV), 0u);
	const float Metallic = clamp(Object.Material.x * MetallicMap, 0.0, 1.0);
	const float RoughnessMap = GetMapValue(texture(sampler2D(RoughnessTexture, MaterialSampler), InUV), 2u);
	const float Roughness = clamp(Object.Material.y * RoughnessMap, 0.04, 1.0);
	const float Alpha = Roughness * Roughness;

	const float NdotL = max(dot(N, L), 0.0);
	const float NdotV = max(dot(N, V), 1e-4);
	const float NdotH = max(dot(N, H), 0.0);
	const float VdotH = max(dot(V, H), 0.0);

	const vec4 Albedo = Object.BaseColor * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV);
	const vec3 F0 = mix(vec3(0.04), Albedo.rgb, Metallic);
	const vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);

	const float D = DistributionGGX(NdotH, Alpha);
	const float G = GeometrySmith(NdotV, NdotL, Roughness);
	const vec3 Specular = D * G * F / max(4.0 * NdotV * NdotL, 1e-4);

	// Diffuse keeps the legacy (un-divided by pi) radiometric scale so that light intensity 1 means "full albedo".
	const vec3 Diffuse = Albedo.rgb * (1.0 - Metallic) * (1.0 - F);
	// The shadow map's biases follow the surface itself, not the bumps a normal map adds.
	const float Shadow = NdotL > 0.0 ? ComputeShadow(InWorldPosition, SurfaceNormal, L) : 1.0;
	const vec3 Direct = (Diffuse + Specular * PI) * View.LightColor.rgb * NdotL * Shadow;
	float Occlusion = GetMapValue(texture(sampler2D(MaterialOcclusionTexture, MaterialSampler), InUV), 4u);
	// Screen space occlusion is that of the solid surfaces, which are behind a blended one.
	const bool bBlended = (Object.Flags & 64u) != 0u;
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
	const vec3 Emitted = Object.Emissive.rgb * texture(sampler2D(EmissiveTexture, MaterialSampler), InUV).rgb;
	OutColor = vec4(Ambient + Direct + Emitted, bBlended ? clamp(Albedo.a, 0.0, 1.0) : 1.0);
	// Last, because the texture reads above need their neighbouring pixels' coordinates.
	if (Albedo.a < Object.Emissive.w)
	{
		discard;
	}
}
