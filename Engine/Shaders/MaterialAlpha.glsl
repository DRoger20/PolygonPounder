// The passes of a material that need no more of its surface than where it is, after the code of its graph, GetOpacity:
// see AlphaTest.frag, Pick.frag and OutlineMask.frag, which do the same with what a mesh renderer says.
#if defined(MATERIAL_PICK)
layout(location = 0) out uint OutId;
#elif defined(MATERIAL_OUTLINE)
layout(location = 0) out float OutMask;
#endif

void main()
{
	ReadPixel();
	const float Opacity = GetOpacity();
#if defined(MATERIAL_PICK) || defined(MATERIAL_OUTLINE)
	const bool bBlended = (PixelObject.Flags & BlendedFlag) != 0u;
	if (Opacity < (bBlended ? 0.5 / 255.0 : PixelObject.AlphaCutoff))
	{
		discard;
	}
#endif
#if defined(MATERIAL_PICK)
	OutId = InObject + 1u;
#elif defined(MATERIAL_OUTLINE)
	OutMask = 1.0;
#else
	gl_SampleMask[0] = GetCoverage(Opacity, PixelObject.AlphaCutoff);
#endif
}
