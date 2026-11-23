#version 450

layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection;
	vec4 LightColor;
	vec4 AmbientColor;
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec4 UVTransform; // xy: UV scale
} Object;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 0, binding = 32) uniform sampler BaseColorSampler;

layout(location = 0) in vec3 InWorldNormal;
layout(location = 1) in vec2 InUV;
layout(location = 0) out vec4 OutColor;

void main()
{
	const vec3 Normal = normalize(InWorldNormal);
	const float NdotL = max(dot(Normal, -View.LightDirection.xyz), 0.0);
	const vec3 Lighting = View.AmbientColor.rgb + View.LightColor.rgb * NdotL;
	const vec4 Albedo = Object.BaseColor * texture(sampler2D(BaseColorTexture, BaseColorSampler), InUV);
	OutColor = vec4(Albedo.rgb * Lighting, Albedo.a);
}
