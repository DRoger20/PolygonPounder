#version 450
#extension GL_GOOGLE_include_directive : require

#include "Object.glsl"
#include "View.glsl"

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec3 InNormal;
layout(location = 2) in vec2 InUV;
layout(location = 3) in vec4 InTangent; // xyz: along U, w: the sign that makes cross(normal, xyz) * w point up the texture
layout(location = 4) in uint InObject;  // per instance: which of Objects this is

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
	gl_Position = View.ViewProjection * WorldPosition;
	// The inverse transpose keeps normals perpendicular under non-uniform scale.
	const mat3 Linear = mat3(World);
	OutWorldNormal = transpose(inverse(Linear)) * InNormal;
	OutUV = InUV * Objects[InObject].UVScale;
	// Tangents follow the surface, so they take the world matrix itself. A mirroring matrix flips the handedness of
	// the cross product, which the sign undoes.
	OutWorldTangent = vec4(Linear * InTangent.xyz, determinant(Linear) < 0.0 ? -InTangent.w : InTangent.w);
	OutObject = InObject;
}
