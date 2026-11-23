#version 450

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec3 InNormal;
layout(location = 2) in vec2 InUV;

// Binding conventions (see Graphics/BindingConventions.h): constant buffers start at binding 0.
layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection; // xyz: direction the light travels, w unused
	vec4 LightColor;     // rgb: colour * intensity
	vec4 AmbientColor;
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec4 UVTransform; // xy: UV scale
} Object;

layout(location = 0) out vec3 OutWorldNormal;
layout(location = 1) out vec2 OutUV;

void main()
{
	gl_Position = View.ViewProjection * (Object.Model * vec4(InPosition, 1.0));
	// The inverse transpose keeps normals perpendicular under non-uniform scale.
	OutWorldNormal = transpose(inverse(mat3(Object.Model))) * InNormal;
	OutUV = InUV * Object.UVTransform.xy;
}
