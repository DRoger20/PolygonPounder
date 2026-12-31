#version 450

// The same block as in Overlay.vert.
layout(push_constant) uniform FOverlay
{
	mat4 ViewProjection;
	vec4 Color; // as the target takes it
} Overlay;

layout(location = 0) out vec4 OutColor;

void main()
{
	OutColor = Overlay.Color;
}
