#version 450

// Marks the pixels an outlined mesh covers (drawn with Pick.vert, whose push constants it shares).
layout(push_constant) uniform FPick
{
	mat4 ModelViewProjection;
	uint Id;
} Pick;

layout(location = 0) out float OutMask;

void main()
{
	OutMask = 1.0;
}
