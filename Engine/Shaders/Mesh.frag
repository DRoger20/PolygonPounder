#version 450
#extension GL_GOOGLE_include_directive : require

#include "Coverage.glsl"
#include "Object.glsl"
#include "Lighting.glsl"

// Set 1 is the material: texture slots 0-5 -> bindings 16-21, sampler slot 0 -> binding 32 (see
// Graphics/BindingConventions.h). Base colour and emissive are sRGB colours; the others are read as linear data.
layout(set = 1, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 1, binding = 17) uniform texture2D NormalTexture;
layout(set = 1, binding = 18) uniform texture2D MetallicTexture;
layout(set = 1, binding = 19) uniform texture2D RoughnessTexture;
layout(set = 1, binding = 20) uniform texture2D MaterialOcclusionTexture;
layout(set = 1, binding = 21) uniform texture2D EmissiveTexture;
layout(set = 1, binding = 32) uniform sampler MaterialSampler;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) centroid in vec2 InUV; // see Alpha.glsl
// On the surface also where a triangle covers only a part of a pixel, whose middle may be behind the next wall.
layout(location = 2) centroid in vec3 InWorldPosition;
layout(location = 3) in vec4 InWorldTangent;
layout(location = 4) flat in uint InObject;
layout(location = 0) out vec4 OutColor;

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

// The channel a map's value is in (see FObject::Flags).
float GetMapValue(vec4 Texel, uint Shift)
{
	return Texel[(Objects[InObject].Flags >> Shift) & 3u];
}

void main()
{
	const FObject Object = Objects[InObject];
	// The back of a double sided surface is the same surface seen from behind, so its normals, bumps included, point
	// the other way. Single sided ones only ever show their front.
	const float Side = gl_FrontFacing ? 1.0 : -1.0;
	const vec3 FrontNormal = normalize(InWorldNormal);
	const float MetallicMap = GetMapValue(texture(sampler2D(MetallicTexture, MaterialSampler), InUV), 0u);
	const float RoughnessMap = GetMapValue(texture(sampler2D(RoughnessTexture, MaterialSampler), InUV), 2u);
	const vec4 Albedo = Object.BaseColor * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV);

	FSurface Surface;
	Surface.Position = InWorldPosition;
	Surface.PlaneNormal = FrontNormal * Side;
	Surface.N = GetShadingNormal(FrontNormal) * Side;
	Surface.Albedo = Albedo.rgb;
	Surface.Metallic = clamp(Object.Material.x * MetallicMap, 0.0, 1.0);
	Surface.Roughness = clamp(Object.Material.y * RoughnessMap, 0.04, 1.0);
	Surface.Occlusion = GetMapValue(texture(sampler2D(MaterialOcclusionTexture, MaterialSampler), InUV), 4u);
	Surface.Emitted = Object.Emissive * texture(sampler2D(EmissiveTexture, MaterialSampler), InUV).rgb;
	Surface.bReceivesShadows = Object.Material.z >= 0.5;
	Surface.bBlended = (Object.Flags & BlendedFlag) != 0u;

	OutColor = vec4(LightSurface(Surface), Surface.bBlended ? clamp(Albedo.a, 0.0, 1.0) : 1.0);
	gl_SampleMask[0] = Surface.bBlended ? 0xFF : GetCoverage(Albedo.a, Object.AlphaCutoff);
}
