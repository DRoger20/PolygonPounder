#version 450
#extension GL_GOOGLE_include_directive : require

// The ground of a landscape (FLandscapeComponent): up to four layers that are mixed by how much of each there is at a
// place. That and the normals come from images with a pixel for each sample of the tile, so the ground looks the same
// however few of its triangles are drawn.
#include "Object.glsl"
#include "Lighting.glsl"

const int NumLayers = 4;

// Set 1 is what the layers look like. Must match FLookConstants in LandscapeRenderer.h. Slots 0-3 are their colours,
// 4-7 their normal maps.
layout(std140, set = 1, binding = 0) uniform FLookConstants
{
	vec4 Colors[NumLayers]; // a: the roughness
	vec4 TexturesPerMetre;
} Look;
layout(set = 1, binding = 16) uniform texture2D ColorTexture0;
layout(set = 1, binding = 17) uniform texture2D ColorTexture1;
layout(set = 1, binding = 18) uniform texture2D ColorTexture2;
layout(set = 1, binding = 19) uniform texture2D ColorTexture3;
layout(set = 1, binding = 20) uniform texture2D NormalTexture0;
layout(set = 1, binding = 21) uniform texture2D NormalTexture1;
layout(set = 1, binding = 22) uniform texture2D NormalTexture2;
layout(set = 1, binding = 23) uniform texture2D NormalTexture3;
layout(set = 1, binding = 32) uniform sampler LayerSampler;

// Set 2 is the tile. Must match FTileConstants in LandscapeRenderer.cpp.
layout(std140, set = 2, binding = 0) uniform FTileConstants
{
	vec4 Values; // xy: where it begins in the landscape, z: metres from sample to sample, w: samples on each side
} Tile;
layout(set = 2, binding = 16) uniform texture2D TileNormals; // x and z: y is up, and follows from them
layout(set = 2, binding = 17) uniform texture2D TileLayers;
layout(set = 2, binding = 32) uniform sampler TileSampler;

layout(location = 1) centroid in vec2 InUV; // from the tile's beginning, in metres of the landscape
layout(location = 2) centroid in vec3 InWorldPosition;
layout(location = 4) flat in uint InObject;
layout(location = 0) out vec4 OutColor;

// What the layers add up to.
struct FGround
{
	vec3 Color;
	float Roughness;
	vec3 Bumps;
};

void AddLayer(inout FGround Ground, texture2D ColorTexture, texture2D NormalTexture, int Layer, float Weight, vec2 UV)
{
	// Not only where there is some of it: that would leave its edges without the right mip level.
	Ground.Color += Weight * Look.Colors[Layer].rgb * texture(sampler2D(ColorTexture, LayerSampler), UV).rgb;
	Ground.Roughness += Weight * Look.Colors[Layer].a;
	Ground.Bumps += Weight * (texture(sampler2D(NormalTexture, LayerSampler), UV).xyz * 2.0 - 1.0);
}

void main()
{
	const vec2 TileUV = (InUV / Tile.Values.z + 0.5) / Tile.Values.w;
	const vec2 Across = texture(sampler2D(TileNormals, TileSampler), TileUV).xy;
	const vec3 GroundNormal = normalize(vec3(Across.x, sqrt(max(1.0 - dot(Across, Across), 1e-4)), Across.y));
	vec4 Weights = texture(sampler2D(TileLayers, TileSampler), TileUV);
	Weights /= max(dot(Weights, vec4(1.0)), 1e-4);

	const vec2 Place = InUV + Tile.Values.xy;
	FGround Ground = FGround(vec3(0.0), 0.0, vec3(0.0));
	AddLayer(Ground, ColorTexture0, NormalTexture0, 0, Weights.x, Place * Look.TexturesPerMetre.x);
	AddLayer(Ground, ColorTexture1, NormalTexture1, 1, Weights.y, Place * Look.TexturesPerMetre.y);
	AddLayer(Ground, ColorTexture2, NormalTexture2, 2, Weights.z, Place * Look.TexturesPerMetre.z);
	AddLayer(Ground, ColorTexture3, NormalTexture3, 3, Weights.w, Place * Look.TexturesPerMetre.w);

	// The textures lie on the ground with their U along X and their top towards -Z.
	const vec3 T = normalize(vec3(GroundNormal.y, -GroundNormal.x, 0.0));
	const vec3 B = cross(GroundNormal, T);
	const vec3 Bent = mat3(T, B, GroundNormal) * Ground.Bumps;
	const mat3 ToWorld = transpose(inverse(mat3(Objects[InObject].World)));

	FSurface Surface;
	Surface.Position = InWorldPosition;
	Surface.PlaneNormal = normalize(ToWorld * GroundNormal);
	Surface.N = normalize(ToWorld * (dot(Bent, Bent) > 1e-6 ? Bent : GroundNormal));
	Surface.Albedo = Ground.Color;
	Surface.Metallic = 0.0;
	Surface.Roughness = clamp(Ground.Roughness, 0.04, 1.0);
	Surface.Occlusion = 1.0;
	Surface.Emitted = vec3(0.0);
	Surface.bReceivesShadows = true;
	Surface.bBlended = false;
	OutColor = vec4(LightSurface(Surface), 1.0);
}
