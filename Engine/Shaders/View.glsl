// What all shaders that draw the scene know of the view: binding set 0. Must match FViewConstants in Renderer.cpp.
// Constant buffers start at binding 0 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection; // xyz: direction the light travels, w unused
	vec4 LightColor;     // rgb: colour * intensity
	vec4 AmbientColor;
	vec4 CameraPosition;
	mat4 InverseViewProjection;
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound, w: 1 when it is the background
	vec4 SH[9];             // cosine convolved radiance, already divided by pi
	mat4 WorldToLight;     // metres: x and y across the light, z the way it shines (see FShadowCascades)
	vec4 ShadowCascades[4]; // xy: middle in light space, z: 1 / width, w: the light space depth where the map begins
	vec4 ShadowRanges;     // for each cascade, the depth from where its map begins to where it ends, in metres
	vec4 ShadowParams;     // x: number of cascades, 0 without shadows, y: depth bias in metres, z: normal offset in texels, w: tan(source angle)
	vec4 ShadowParams2;    // x: 1 / shadow map size, y: how far in front of the camera shadows fade out, z: 1 / over how many metres
	vec4 ScreenParams;  // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound, w: the time in seconds
	vec4 LocalLightParams; // x: scale and y: offset of the clusters' slices (see FLightClusters), z: 1 if there are point or spot lights, w: 1 / shadow atlas size
	vec4 Background; // rgb: the camera's clear colour
	vec4 FogColor;   // rgb: its colour, a: how much of it there is at most, 0 without fog
	vec4 FogParams;  // x: its density at the camera's height, y: how much thinner it gets per metre up, z: where it begins, in metres
	vec4 FogGlow;    // rgb: what is added to its colour towards the sun
} View;
