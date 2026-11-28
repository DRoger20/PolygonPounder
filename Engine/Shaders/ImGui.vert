#version 450

// Dear ImGui vertices: positions in display pixels (y down), UVs, and an sRGB colour packed as RGBA8.
layout(location = 0) in vec2 InPosition;
layout(location = 1) in vec2 InUV;
layout(location = 2) in vec4 InColor;

layout(push_constant) uniform FImGuiConstants
{
	vec2 Scale;     // 2 / display size, with y negated: pixels (y down) to clip space (y up)
	vec2 Translate; // the display rectangle's top left corner lands on clip (-1, 1)
	vec4 Output;    // x: 1 when the target is an sRGB format (colours must be written in linear space)
} Constants;

layout(location = 0) out vec2 OutUV;
layout(location = 1) out vec4 OutColor;

void main()
{
	OutUV = InUV;
	OutColor = InColor;
	// NVRHI flips the Vulkan viewport, so clip space is y up like Direct3D and OpenGL.
	gl_Position = vec4(InPosition * Constants.Scale + Constants.Translate, 0.0, 1.0);
}
