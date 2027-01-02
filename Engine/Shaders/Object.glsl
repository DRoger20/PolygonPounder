// The meshes of the scene, one entry each, which every pass that draws them reads. A draw call draws one or more copies
// of a mesh, and each copy comes with its index in here. Must match FObjectData in Renderer.cpp.
struct FObject
{
	mat4 World;
	vec4 BaseColor;
	vec2 UVScale;
	uint Flags;        // bits 0-5: the channels of the metallic, roughness and occlusion maps, 2 bits each; bit 6: BlendedFlag
	float AlphaCutoff; // the alpha below which the surface is absent, or casts no shadow if it is blended
	vec4 Material;     // x: metallic, y: roughness, z: 1 when the surface receives shadows, w: normal scale (0: no normal map)
	vec3 Emissive;     // emitted light (colour * intensity)
	vec4 CustomData;   // for materials from the Material Editor
};

const uint BlendedFlag = 1u << 6;

// Structured buffer slot 4 -> binding 20, in both layouts that set 0 has in these passes.
layout(std430, set = 0, binding = 20) readonly buffer FObjects
{
	FObject Objects[];
};
