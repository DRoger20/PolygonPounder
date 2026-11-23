#version 450

layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection;
	vec4 LightColor;
	vec4 AmbientColor;
	vec4 CameraPosition;
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec4 UVTransform; // xy: UV scale
	vec4 Material;    // x: metallic, y: roughness
} Object;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 0, binding = 32) uniform sampler BaseColorSampler;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) in vec2 InUV;
layout(location = 2) in vec3 InWorldPosition;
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

void main()
{
	const vec3 N = normalize(InWorldNormal);
	const vec3 V = normalize(View.CameraPosition.xyz - InWorldPosition);
	const vec3 L = -normalize(View.LightDirection.xyz);
	const vec3 H = normalize(V + L);

	const float Metallic = clamp(Object.Material.x, 0.0, 1.0);
	const float Roughness = clamp(Object.Material.y, 0.04, 1.0);
	const float Alpha = Roughness * Roughness;

	const float NdotL = max(dot(N, L), 0.0);
	const float NdotV = max(dot(N, V), 1e-4);
	const float NdotH = max(dot(N, H), 0.0);
	const float VdotH = max(dot(V, H), 0.0);

	const vec4 Albedo = Object.BaseColor * texture(sampler2D(BaseColorTexture, BaseColorSampler), InUV);
	const vec3 F0 = mix(vec3(0.04), Albedo.rgb, Metallic);
	const vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);

	const float D = DistributionGGX(NdotH, Alpha);
	const float G = GeometrySmith(NdotV, NdotL, Roughness);
	const vec3 Specular = D * G * F / max(4.0 * NdotV * NdotL, 1e-4);

	// Diffuse keeps the legacy (un-divided by pi) radiometric scale so that light intensity 1 means "full albedo".
	const vec3 Diffuse = Albedo.rgb * (1.0 - Metallic) * (1.0 - F);
	const vec3 Direct = (Diffuse + Specular * PI) * View.LightColor.rgb * NdotL;
	const vec3 Ambient = Albedo.rgb * (1.0 - Metallic) * View.AmbientColor.rgb;
	OutColor = vec4(Ambient + Direct, Albedo.a);
}
