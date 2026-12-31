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
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound
	vec4 SH[9];             // cosine convolved radiance, already divided by pi
	mat4 LightViewProjection;
	vec4 ShadowParams;  // x: 1 when shadows are active, y: depth bias (0..1 depth units), z: normal offset in texels, w: tan(source angle)
	vec4 ShadowParams2; // x: 1 / shadow map size, y: light depth range in world units
	vec4 ScreenParams;  // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound
} View;
