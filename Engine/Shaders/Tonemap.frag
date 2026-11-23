#version 450

layout(push_constant) uniform FTonemap
{
	float Exposure;
	uint Mode;       // 0 linear (clamp only), 1 Reinhard, 2 ACES
	uint bEncodeSRGB;
	uint Padding;
} Tonemap;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D HdrTexture;
layout(set = 0, binding = 32) uniform sampler HdrSampler;

layout(location = 0) in vec2 InUV;
layout(location = 0) out vec4 OutColor;

// Narkowicz ACES filmic fit.
vec3 ACESFilm(vec3 X)
{
	const float A = 2.51;
	const float B = 0.03;
	const float C = 2.43;
	const float D = 0.59;
	const float E = 0.14;
	return clamp((X * (A * X + B)) / (X * (C * X + D) + E), 0.0, 1.0);
}

vec3 LinearToSRGB(vec3 Linear)
{
	const vec3 Low = Linear * 12.92;
	const vec3 High = 1.055 * pow(Linear, vec3(1.0 / 2.4)) - 0.055;
	return mix(Low, High, step(vec3(0.0031308), Linear));
}

void main()
{
	const vec4 Hdr = texture(sampler2D(HdrTexture, HdrSampler), InUV);
	vec3 Color = max(Hdr.rgb, vec3(0.0)) * Tonemap.Exposure;
	if (Tonemap.Mode == 1u)
	{
		Color = Color / (1.0 + Color);
	}
	else if (Tonemap.Mode == 2u)
	{
		Color = ACESFilm(Color);
	}
	Color = clamp(Color, 0.0, 1.0);
	if (Tonemap.bEncodeSRGB != 0u)
	{
		Color = LinearToSRGB(Color);
	}
	OutColor = vec4(Color, Hdr.a);
}
