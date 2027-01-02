#version 450
#extension GL_GOOGLE_include_directive : require

// Draws a mesh as Silhouette.vert does, for shadows, picking and the outline mask, with all that Mesh.vert tells the
// pixel shader: for materials from the Material Editor, whose opacity can depend on any of it.
#include "Object.glsl"
#include "WorldDirections.glsl"

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec3 InNormal;
layout(location = 2) in vec2 InUV;
layout(location = 3) in vec4 InTangent;
layout(location = 4) in uint InObject; // per instance: which of Objects this is

layout(push_constant) uniform FSilhouette
{
	mat4 ViewProjection;
} Silhouette;

layout(location = 0) out vec3 OutWorldNormal;
layout(location = 1) out vec2 OutUV;
layout(location = 2) out vec3 OutWorldPosition;
layout(location = 3) out vec4 OutWorldTangent;
layout(location = 4) flat out uint OutObject;

void main()
{
	const mat4 World = Objects[InObject].World;
	const vec4 WorldPosition = World * vec4(InPosition, 1.0);
	OutWorldPosition = WorldPosition.xyz;
	gl_Position = Silhouette.ViewProjection * WorldPosition;
	GetWorldDirections(World, InNormal, InTangent, OutWorldNormal, OutWorldTangent);
	OutUV = InUV * Objects[InObject].UVScale;
	OutObject = InObject;
}
