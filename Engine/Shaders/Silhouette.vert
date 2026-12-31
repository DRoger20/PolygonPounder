#version 450
#extension GL_GOOGLE_include_directive : require

// Draws a mesh's shape alone, for shadows, picking and the outline mask.
#include "Object.glsl"

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec2 InUV;
layout(location = 2) in uint InObject; // per instance: which of Objects this is

layout(push_constant) uniform FSilhouette
{
	mat4 ViewProjection;
} Silhouette;

// At the locations Mesh.vert has them at, because AlphaTest.frag follows either.
layout(location = 1) out vec2 OutUV;
layout(location = 4) flat out uint OutObject;

void main()
{
	gl_Position = Silhouette.ViewProjection * (Objects[InObject].World * vec4(InPosition, 1.0));
	OutUV = InUV * Objects[InObject].UVScale;
	OutObject = InObject;
}
