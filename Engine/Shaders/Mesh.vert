#version 450

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec3 InNormal;
layout(location = 2) in vec2 InUV;
layout(location = 3) in vec4 InTangent; // xyz: along U, w: the sign that makes cross(normal, xyz) * w point up the texture

// Binding conventions (see Graphics/BindingConventions.h): constant buffers start at binding 0.
layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection; // xyz: direction the light travels, w unused
	vec4 LightColor;     // rgb: colour * intensity
	vec4 AmbientColor;
	vec4 CameraPosition;
	mat4 InverseViewProjection;
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound
	vec4 SH[9];             // cosine convolved radiance, already divided by pi
	mat4 LightViewProjection;
	vec4 ShadowParams;  // x: 1 when shadows are active, y: depth bias (0..1 depth units), z: normal offset in texels, w: tan(source angle)
	vec4 ShadowParams2; // x: 1 / shadow map size, y: light depth range in world units
	vec4 ScreenParams;  // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound
} View;

layout(push_constant) uniform FObject
{
	mat4 Model;
	vec4 BaseColor;
	vec2 UVScale;
	uint Flags;       // bits 0-5: the channels of the metallic, roughness and occlusion maps, 2 bits each; bit 6: blended
	uint Id;          // picking only (see Pick.frag)
	vec4 Material;    // x: metallic, y: roughness, z: 1 when the surface receives shadows, w: normal scale (0: no normal map)
	vec4 Emissive;    // rgb: emitted light (colour * intensity), w: the alpha below which the surface is absent
} Object;

layout(location = 0) out vec3 OutWorldNormal;
layout(location = 1) out vec2 OutUV;
layout(location = 2) out vec3 OutWorldPosition;
layout(location = 3) out vec4 OutWorldTangent;

void main()
{
	const vec4 WorldPosition = Object.Model * vec4(InPosition, 1.0);
	OutWorldPosition = WorldPosition.xyz;
	gl_Position = View.ViewProjection * WorldPosition;
	// The inverse transpose keeps normals perpendicular under non-uniform scale.
	OutWorldNormal = transpose(inverse(mat3(Object.Model))) * InNormal;
	OutUV = InUV * Object.UVScale;
	// Tangents follow the surface, so they take the model matrix itself. A mirroring matrix flips the handedness of
	// the cross product, which the sign undoes.
	const mat3 Linear = mat3(Object.Model);
	OutWorldTangent = vec4(Linear * InTangent.xyz, determinant(Linear) < 0.0 ? -InTangent.w : InTangent.w);
}
