#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

// Tone maps an anti-aliased image and makes one colour of each pixel's samples. In this order, since the mean of a
// very bright sample and a dark one would be very bright too, and edges in front of lights as jagged as before.
#include "Tonemap.glsl"

layout(set = 0, binding = 16) uniform texture2DMS HdrTexture;

layout(location = 0) out vec4 OutColor;

void main()
{
	vec4 Sum = vec4(0.0);
	for (int Index = 0; Index < int(Tonemap.NumSamples); ++Index)
	{
		const vec4 Hdr = texelFetch(HdrTexture, ivec2(gl_FragCoord.xy), Index);
		Sum += vec4(MapTone(Hdr.rgb), Hdr.a);
	}
	const vec4 Mean = Sum / float(Tonemap.NumSamples);
	OutColor = vec4(EncodeForTarget(Mean.rgb), Mean.a);
}
