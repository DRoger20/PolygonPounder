#version 450
#extension GL_GOOGLE_include_directive : require

// Marks the pixels an outlined mesh covers (after Silhouette.vert), except where it is absent.
#include "Alpha.glsl"

layout(location = 0) out float OutMask;

void main()
{
	if (GetAlpha() < GetVisibleCutoff())
	{
		discard;
	}
	OutMask = 1.0;
}
