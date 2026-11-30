#version 450

layout(push_constant) uniform FPick
{
	mat4 ModelViewProjection;
	uint Id;
} Pick;

layout(location = 0) out uint OutId;

void main()
{
	OutId = Pick.Id;
}
