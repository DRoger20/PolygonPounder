#version 450

layout(location = 0) in vec2 InUV;
layout(location = 1) in vec4 InColor;

layout(push_constant) uniform FWidget
{
	vec2 TargetSize;
	float DistancePerTexel; // above 0 for text: how much a glyph's distance field changes from one texel to the next
	uint bLinearize;        // 1 for sRGB targets, which encode the output again
} Widget;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D WidgetTexture;
layout(set = 0, binding = 32) uniform sampler WidgetSampler;

layout(location = 0) out vec4 OutColor;

vec3 SRGBToLinear(vec3 Encoded)
{
	const vec3 Low = Encoded / 12.92;
	const vec3 High = pow((Encoded + 0.055) / 1.055, vec3(2.4));
	return mix(Low, High, step(vec3(0.04045), Encoded));
}

void main()
{
	const vec4 Texel = texture(sampler2D(WidgetTexture, WidgetSampler), InUV);
	vec4 Color = InColor;
	if (Widget.DistancePerTexel > 0.0)
	{
		// A font's atlas: 0.5 is the outline, and the glyph fades over one pixel of the target there.
		const vec2 TexelsPerPixel = fwidth(InUV) * vec2(textureSize(sampler2D(WidgetTexture, WidgetSampler), 0));
		const float DistancePerPixel =
			max(Widget.DistancePerTexel * 0.5 * (TexelsPerPixel.x + TexelsPerPixel.y), 1e-6);
		Color.a *= clamp((Texel.r - 0.5) / DistancePerPixel + 0.5, 0.0, 1.0);
	}
	else
	{
		Color *= Texel;
	}
	Color = clamp(Color, 0.0, 1.0);
	OutColor = vec4(Widget.bLinearize != 0u ? SRGBToLinear(Color.rgb) : Color.rgb, Color.a);
}
