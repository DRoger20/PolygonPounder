#version 450
#extension GL_GOOGLE_include_directive : require

// Leaves out the parts of a surface its alpha makes absent, in the passes that write only depth (the pre-pass, after
// Mesh.vert, and shadows, after Silhouette.vert). Opaque surfaces need no pixel shader there.
#include "Alpha.glsl"

void main()
{
	if (GetAlpha() < Objects[InObject].AlphaCutoff)
	{
		discard;
	}
}
