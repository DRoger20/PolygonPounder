#version 450
#extension GL_GOOGLE_include_directive : require

// Writes which mesh is at the picked pixel (after Silhouette.vert), except where it is absent: its index in Objects plus
// one, since 0 is nothing.
#include "Alpha.glsl"

layout(location = 0) out uint OutId;

void main()
{
	if (GetAlpha() < GetVisibleCutoff())
	{
		discard;
	}
	OutId = InObject + 1u;
}
