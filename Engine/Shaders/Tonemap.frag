#version 450
#extension GL_GOOGLE_include_directive : require

#include "Tonemap.glsl"

// Texture slot 0 -> binding 16, sampler slot 0 -> binding 32 (see Graphics/BindingConventions.h).
layout(set = 0, binding = 16) uniform texture2D HdrTexture;
layout(set = 0, binding = 32) uniform sampler HdrSampler;

layout(location = 0) in vec2 InUV;
layout(location = 0) out vec4 OutColor;

void main()
{
	const vec4 Hdr = texture(sampler2D(HdrTexture, HdrSampler), InUV);
	OutColor = vec4(EncodeForTarget(MapTone(Hdr.rgb)), Hdr.a);
}
