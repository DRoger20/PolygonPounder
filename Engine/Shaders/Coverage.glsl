// Which of a pixel's samples a surface with holes covers, for gl_SampleMask, from its alpha. The edge of a hole is where
// alpha passes the cutoff, and how far away that is follows from how fast alpha changes from pixel to pixel, so a pixel
// at an edge covers a part of its samples and the edge is as smooth as the mesh's own. All passes that draw a surface into
// the same depth buffer have to agree about it.
int GetCoverage(float Alpha, float Cutoff)
{
	const float Change = fwidth(Alpha);
	float Covered = Alpha >= Cutoff ? 1.0 : 0.0;
	if (Cutoff > 0.0 && Change > 1e-4)
	{
		Covered = (Alpha - Cutoff) / Change + 0.5;
	}
	// How much of the pixel has to be covered for each sample to be. The first one alone, without anti-aliasing, is at a
	// half, which is the cutoff itself; the first two, four and eight are spread evenly enough.
	const float Thresholds[8] = float[](0.5, 0.125, 0.875, 0.375, 0.25, 0.75, 0.625, 0.9375);
	int Mask = 0;
	for (int Index = 0; Index < 8; ++Index)
	{
		Mask |= Covered >= Thresholds[Index] ? 1 << Index : 0;
	}
	return Mask;
}
