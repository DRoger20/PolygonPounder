#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>

#include <optional>
#include <string>
#include <vector>

/** CPU side linear floating point RGB image, row 0 at the top. Used for HDR environment maps. */
struct FHdrImage
{
	uint32 Width = 0;
	uint32 Height = 0;
	std::vector<glm::vec3> Pixels;

	bool IsValid() const;

	/** Returns black for out-of-range coordinates. */
	glm::vec3 GetPixel(uint32 X, uint32 Y) const;
	void SetPixel(uint32 X, uint32 Y, const glm::vec3& Color);

	/** Bilinear sample of an equirectangular image: U wraps horizontally, V clamps at the poles. UV in [0, 1]. */
	glm::vec3 SampleEquirect(const glm::vec2& UV) const;

	/** Averages 2x2 blocks (rounding sizes down, never below 1x1). */
	FHdrImage Downsampled() const;

	static FHdrImage CreateSolid(uint32 Width, uint32 Height, const glm::vec3& Color);

	/**
	 * Procedural equirectangular sky: Zenith above the horizon fading to Horizon, Ground below it, plus an optional
	 * disc-shaped sun. SunDirection points from the scene towards the sun and must be normalised. Pass a zero
	 * SunRadiusRadians to omit the sun.
	 */
	static FHdrImage CreateGradientSky(uint32 Width,
									   uint32 Height,
									   const glm::vec3& Zenith,
									   const glm::vec3& Horizon,
									   const glm::vec3& Ground,
									   const glm::vec3& SunDirection = glm::vec3(0.0f, 1.0f, 0.0f),
									   const glm::vec3& SunColor = glm::vec3(0.0f),
									   float SunRadiusRadians = 0.0f);
};

/**
 * Decodes Radiance .hdr bytes. 8-bit formats (PNG, JPEG, BMP, TGA) are accepted too and converted from sRGB-like
 * gamma 2.2 to linear, so LDR panoramas can serve as environments. Returns nullopt for corrupt or unsupported data.
 */
std::optional<FHdrImage> LoadHdrImageFromMemory(const uint8* Data, size_t Size);

/** Reads and decodes a file as LoadHdrImageFromMemory does. Returns nullopt if it is missing or cannot be decoded. */
std::optional<FHdrImage> LoadHdrImageFromFile(const std::string& Path);

/** Encodes as Radiance .hdr. Returns an empty vector for invalid images. */
std::vector<uint8> EncodeHdr(const FHdrImage& Image);
