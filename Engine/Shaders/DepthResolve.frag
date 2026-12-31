#version 450
#extension GL_EXT_samplerless_texture_functions : require

// Writes one depth per pixel from the several of an anti-aliased image, for what reads the scene's depth: ambient
// occlusion, and widgets that are in the world. It is the first sample's, since a mean of two surfaces' would be
// on neither.
layout(set = 0, binding = 16) uniform texture2DMS DepthTexture;

void main()
{
	gl_FragDepth = texelFetch(DepthTexture, ivec2(gl_FragCoord.xy), 0).r;
}
