#version 450

// One instance per rectangle of the user interface, drawn as a strip of its four corners.
layout(location = 0) in vec4 InRect;  // top left and size, in pixels of the target with y down
layout(location = 1) in vec4 InUV;    // the texture coordinates of its top left and bottom right
layout(location = 2) in vec4 InColor; // authored for display
layout(location = 3) in float InDepth; // surfaces nearer than that hide it; 0 for none

layout(push_constant) uniform FWidget
{
	vec2 TargetSize;
	float DistancePerTexel;
	uint bLinearize;
} Widget;

layout(location = 0) out vec2 OutUV;
layout(location = 1) out vec4 OutColor;

void main()
{
	const vec2 Corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
	const vec2 Position = (InRect.xy + Corner * InRect.zw) / Widget.TargetSize;
	OutUV = mix(InUV.xy, InUV.zw, Corner);
	OutColor = InColor;
	// NVRHI flips the Vulkan viewport, so clip space is y up.
	gl_Position = vec4(Position.x * 2.0 - 1.0, 1.0 - Position.y * 2.0, InDepth, 1.0);
}
