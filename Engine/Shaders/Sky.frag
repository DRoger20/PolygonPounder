#version 450

layout(set = 0, binding = 0) uniform FView
{
	mat4 ViewProjection;
	vec4 LightDirection;
	vec4 LightColor;
	vec4 AmbientColor;
	vec4 CameraPosition;
	mat4 InverseViewProjection;
	vec4 EnvironmentParams; // x: intensity, y: highest mip level, z: 1 when an environment is bound
	vec4 SH[9];
	mat4 LightViewProjection;
	vec4 ShadowParams;  // x: 1 when shadows are active, y: depth bias (0..1 depth units), z: normal offset in texels, w: tan(source angle)
	vec4 ShadowParams2; // x: 1 / shadow map size, y: light depth range in world units
	vec4 ScreenParams;  // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound
} View;

layout(set = 0, binding = 17) uniform texture2D EnvironmentTexture;
layout(set = 0, binding = 33) uniform sampler EnvironmentSampler;

layout(location = 0) in vec2 InUV;
layout(location = 1) in vec2 InNDC;
layout(location = 0) out vec4 OutColor;

const float PI = 3.14159265359;

void main()
{
	const vec4 Far = View.InverseViewProjection * vec4(InNDC, 1.0, 1.0);
	const vec3 Direction = normalize(Far.xyz / Far.w - View.CameraPosition.xyz);
	const vec2 UV = vec2(atan(Direction.x, -Direction.z) / (2.0 * PI) + 0.5, acos(clamp(Direction.y, -1.0, 1.0)) / PI);
	OutColor = vec4(textureLod(sampler2D(EnvironmentTexture, EnvironmentSampler), UV, 0.0).rgb * View.EnvironmentParams.x, 1.0);
}
