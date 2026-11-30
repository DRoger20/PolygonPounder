#version 450

// Paints the outline: pixels outside the mask with a masked pixel within Radius pixels.
layout(push_constant) uniform FOutline
{
	vec4 Color;      // authored for display, like UI colours
	int Radius;
	uint bLinearize; // 1 for sRGB targets, which encode the output again
	uint Padding0;
	uint Padding1;
} Outline;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D MaskTexture;
layout(set = 0, binding = 32) uniform sampler MaskSampler;

layout(location = 0) out vec4 OutColor;

vec3 SRGBToLinear(vec3 Encoded)
{
	const vec3 Low = Encoded / 12.92;
	const vec3 High = pow((Encoded + 0.055) / 1.055, vec3(2.4));
	return mix(Low, High, step(vec3(0.04045), Encoded));
}

void main()
{
	// The mask is rendered with the same viewport as the target, so framebuffer pixels line up.
	const ivec2 Pixel = ivec2(gl_FragCoord.xy);
	const ivec2 Size = textureSize(sampler2D(MaskTexture, MaskSampler), 0);
	if (texelFetch(sampler2D(MaskTexture, MaskSampler), Pixel, 0).r > 0.5)
	{
		discard;
	}
	for (int Y = -Outline.Radius; Y <= Outline.Radius; ++Y)
	{
		for (int X = -Outline.Radius; X <= Outline.Radius; ++X)
		{
			const ivec2 Neighbour = Pixel + ivec2(X, Y);
			if (X * X + Y * Y > Outline.Radius * Outline.Radius || any(lessThan(Neighbour, ivec2(0))) ||
				any(greaterThanEqual(Neighbour, Size)))
			{
				continue;
			}
			if (texelFetch(sampler2D(MaskTexture, MaskSampler), Neighbour, 0).r > 0.5)
			{
				const vec3 Color = Outline.bLinearize != 0u ? SRGBToLinear(Outline.Color.rgb) : Outline.Color.rgb;
				OutColor = vec4(Color, Outline.Color.a);
				return;
			}
		}
	}
	discard;
}
