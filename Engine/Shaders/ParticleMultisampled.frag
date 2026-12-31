#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "View.glsl"

// For an anti-aliased image: a particle behind an edge shows in the samples beside it.
layout(set = 1, binding = 16) uniform texture2DMS DepthTexture;

float ReadDepth(int Sample)
{
	return texelFetch(DepthTexture, ivec2(gl_FragCoord.xy), Sample).r;
}

#include "Particle.glsl"
