#version 450

// Draws a mesh's shape alone, for shadows, picking and the outline mask: Object.Model goes straight to clip space.
layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec2 InUV;

// Must match the FObject block in Mesh.vert.
layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec2 UVScale;
	uint Flags;
	uint Id;
	vec4 Material;
	vec4 Emissive;
} Object;

// The location Mesh.vert has it at, because AlphaTest.frag follows either.
layout(location = 1) out vec2 OutUV;

void main()
{
	gl_Position = Object.Model * vec4(InPosition, 1.0);
	OutUV = InUV * Object.UVScale;
}
