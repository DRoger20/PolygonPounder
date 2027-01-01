#pragma once

#include "Core/CoreTypes.h"

#include <vector>

struct FColor8
{
	uint8 R = 255;
	uint8 G = 255;
	uint8 B = 255;
	uint8 A = 255;

	constexpr bool operator==(const FColor8&) const = default;
};

/** CPU side image: tightly packed 8 bit RGBA, row 0 at the top. */
struct FImageData
{
	uint32 Width = 0;
	uint32 Height = 0;
	std::vector<uint8> Pixels;

	/** True when the dimensions are non-zero and the pixel buffer has exactly Width * Height * 4 bytes. */
	bool IsValid() const;

	/** Returns transparent black for out-of-range coordinates. */
	FColor8 GetPixel(uint32 X, uint32 Y) const;

	void SetPixel(uint32 X, uint32 Y, const FColor8& Color);

	/** Number of mip levels in a full chain down to 1x1 (including this level). */
	uint32 GetFullMipCount() const;

	static FImageData CreateSolid(uint32 Width, uint32 Height, const FColor8& Color);

	/** Alternating Cell x Cell squares; the top-left square uses ColorA. */
	static FImageData
	CreateCheckerboard(uint32 Width, uint32 Height, uint32 Cell, const FColor8& ColorA, const FColor8& ColorB);
};

/** A picture of heights, from 0 (black) to 1 (white), row 0 at the top. */
struct FHeightImage
{
	uint32 Width = 0;
	uint32 Height = 0;
	std::vector<float> Values;

	/** True when the dimensions are non-zero and there are exactly Width * Height values. */
	bool IsValid() const { return Width > 0 && Height > 0 && Values.size() == static_cast<size_t>(Width) * Height; }
};

/**
 * Generates the mip levels below the base image with a 2x2 box filter, halving (rounding down, minimum 1) each
 * step until 1x1. The returned vector does NOT include the base level. Returns an empty vector for invalid input.
 * For odd sizes the last source row/column is dropped from the average at that level.
 */
std::vector<FImageData> GenerateMipChain(const FImageData& Base);

/**
 * The whole image, smaller or larger, in the middle of a square of Size pixels with nothing beside it: each pixel is
 * the mean of the part of the image that it covers. Empty for an invalid image.
 */
FImageData MakeSquareImage(const FImageData& Image, uint32 Size);
