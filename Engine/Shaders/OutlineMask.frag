#version 450

// Marks the pixels an outlined mesh covers (after Silhouette.vert), except where it is absent.
layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec2 UVScale;
	uint Flags;
	uint Id;
	vec4 Material;
	vec4 Emissive; // w: alpha cutoff
} Object;

layout(set = 1, binding = 16) uniform texture2D BaseColorTexture;
layout(set = 1, binding = 32) uniform sampler MaterialSampler;

layout(location = 1) in vec2 InUV;
layout(location = 0) out float OutMask;

void main()
{
	if (Object.BaseColor.a * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV).a < Object.Emissive.w)
	{
		discard;
	}
	OutMask = 1.0;
}
