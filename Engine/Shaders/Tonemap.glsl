// From the scene's linear colours to what the target shows, for the pixel shaders of the tone mapping pass.
layout(push_constant) uniform FTonemap
{
	float Exposure;
	uint Mode;       // 0 linear (clamp only), 1 Reinhard, 2 ACES
	uint bEncodeSRGB;
	uint NumSamples; // of a pixel of the scene's colour
} Tonemap;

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

// The colour on the display, still linear, from 0 to 1.
vec3 MapTone(vec3 Hdr)
{
	vec3 Color = max(Hdr, vec3(0.0)) * Tonemap.Exposure;
	if (Tonemap.Mode == 1u)
	{
		Color = Color / (1.0 + Color);
	}
	else if (Tonemap.Mode == 2u)
	{
		Color = ACESFilm(Color);
	}
	return clamp(Color, 0.0, 1.0);
}

vec3 EncodeForTarget(vec3 Color)
{
	return Tonemap.bEncodeSRGB != 0u ? LinearToSRGB(Color) : Color;
}
