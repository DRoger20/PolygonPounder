#version 450

// Leaves out the parts of a surface its alpha makes absent, in the passes that write only depth (the pre-pass, after
// Mesh.vert, and shadows, after Silhouette.vert). Opaque surfaces need no pixel shader there.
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

void main()
{
	if (Object.BaseColor.a * texture(sampler2D(BaseColorTexture, MaterialSampler), InUV).a < Object.Emissive.w)
	{
		discard;
	}
}
