#version 450

// Triangles in the world that are drawn over the scene's image (FRenderView::Overlay).
layout(location = 0) in vec3 InPosition;

// The same block as in Overlay.frag.
layout(push_constant) uniform FOverlay
{
	mat4 ViewProjection;
	vec4 Color;
} Overlay;

void main()
{
	gl_Position = Overlay.ViewProjection * vec4(InPosition, 1.0);
}
