#pragma once

#include "Core/HdrImage.h"

/**
 * CPU side image based lighting preparation. Environments are equirectangular: u = 0.5 looks down -Z, u increases
 * towards +X, v = 0 is straight up (+Y) and v = 1 straight down.
 */

glm::vec2 DirectionToEquirectUV(const glm::vec3& Direction);
glm::vec3 EquirectUVToDirection(const glm::vec2& UV);

/** Order 2 (9 coefficient) spherical harmonics of incoming radiance. */
struct FSphericalHarmonics9
{
	glm::vec3 Coefficients[9] = {};
};

/** Projects an equirectangular radiance map, weighting each texel by its solid angle. */
FSphericalHarmonics9 ProjectToSH9(const FHdrImage& Environment);

/**
 * Cosine convolved SH evaluation, normalised by pi: the result is the diffuse radiance leaving a white surface with
 * the given normal, so a uniform environment of radiance L returns L.
 */
glm::vec3 EvaluateIrradianceSH9(const FSphericalHarmonics9& SH, const glm::vec3& Normal);

/**
 * Premultiplies the SH basis constants and cosine band factors into the coefficients so a shader can evaluate
 * irradiance with a plain polynomial in the normal:
 *   C0 + C1 y + C2 z + C3 x + C4 xy + C5 yz + C6 (3z^2 - 1) + C7 xz + C8 (x^2 - y^2)
 * The result matches EvaluateIrradianceSH9 (before its clamp to zero).
 */
FSphericalHarmonics9 PackSH9ForShader(const FSphericalHarmonics9& SH);

/**
 * Builds the specular prefilter chain. Level 0 is the source and level i is the GGX convolution for roughness
 * i / (NumLevels - 1) at half the previous resolution (never below 1x1), using filtered importance sampling.
 * NumLevels is clamped to the number of levels a full mip chain would have.
 */
std::vector<FHdrImage>
BuildPrefilteredEnvironmentChain(const FHdrImage& Source, uint32 NumLevels, uint32 NumSamples = 64);
