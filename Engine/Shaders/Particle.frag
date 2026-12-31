#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "View.glsl"

// For an image with one sample per pixel.
layout(set = 1, binding = 16) uniform texture2D DepthTexture;

float ReadDepth(int Sample)
{
	return texelFetch(DepthTexture, ivec2(gl_FragCoord.xy), 0).r;
}

#include "Particle.glsl"
