// How kernels of samples are spread.

// A value from 0 to 1 for each pixel that differs a lot between neighbours, so that they look at different samples.
float InterleavedGradientNoise(vec2 Position)
{
	return fract(52.9829189 * fract(dot(Position, vec2(0.06711056, 0.00583715))));
}

// A turn by the golden angle: points on a spiral with this between them cover a disk evenly.
const mat2 GoldenTurn = mat2(-0.7373688, 0.6754903, -0.6754903, -0.7373688);
