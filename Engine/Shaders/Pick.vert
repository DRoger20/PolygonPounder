#version 450

// Entity picking: the object's model-view-projection (with the pick matrix that blows the picked pixel up to the
// whole 1x1 target) and the id the fragment shader writes.
layout(location = 0) in vec3 InPosition;

layout(push_constant) uniform FPick
{
	mat4 ModelViewProjection;
	uint Id;
} Pick;

void main()
{
	gl_Position = Pick.ModelViewProjection * vec4(InPosition, 1.0);
}
