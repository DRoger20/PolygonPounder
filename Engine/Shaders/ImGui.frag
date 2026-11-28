#version 450

layout(location = 0) in vec2 InUV;
layout(location = 1) in vec4 InColor;

layout(push_constant) uniform FImGuiConstants
{
	vec2 Scale;
	vec2 Translate;
	vec4 Output; // x: 1 when the target is an sRGB format
} Constants;

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D UiTexture;
layout(set = 0, binding = 32) uniform sampler UiSampler;

layout(location = 0) out vec4 OutColor;

vec3 SrgbToLinear(vec3 Color)
{
	return mix(Color / 12.92, pow((Color + 0.055) / 1.055, vec3(2.4)), greaterThan(Color, vec3(0.04045)));
}

void main()
{
	vec4 Color = InColor * texture(sampler2D(UiTexture, UiSampler), InUV);
	// ImGui colours are authored for direct display. An sRGB target encodes on write, so hand it linear values to
	// get the same pixels as a UNORM target would.
	if (Constants.Output.x > 0.5)
	{
		Color.rgb = SrgbToLinear(Color.rgb);
	}
	OutColor = Color;
}
