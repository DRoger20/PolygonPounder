#version 450
#extension GL_GOOGLE_include_directive : require

#include "View.glsl"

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
