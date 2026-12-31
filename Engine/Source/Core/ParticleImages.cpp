#include "Core/ParticleImages.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace
{
/** A number from 0 to 1 for a point of a grid: always the same one, and no pattern. */
float GetGridNoise(const glm::ivec2& Point)
{
	uint32 Hash = static_cast<uint32>(Point.x) * 0x9E3779B1u ^ static_cast<uint32>(Point.y) * 0x85EBCA77u;
	Hash = (Hash ^ Hash >> 15) * 0x2C1B3C6Du;
	Hash = (Hash ^ Hash >> 12) * 0x297A2D39u;
	Hash ^= Hash >> 15;
	return static_cast<float>(Hash & 0xFFFFu) / 65535.0f;
}

float GetSmoothNoise(const glm::vec2& Point)
{
	const glm::vec2 Floor = glm::floor(Point);
	const glm::ivec2 Cell(Floor);
	const glm::vec2 Between = glm::smoothstep(glm::vec2(0.0f), glm::vec2(1.0f), Point - Floor);
	return glm::mix(glm::mix(GetGridNoise(Cell), GetGridNoise(Cell + glm::ivec2(1, 0)), Between.x),
					glm::mix(GetGridNoise(Cell + glm::ivec2(0, 1)), GetGridNoise(Cell + glm::ivec2(1, 1)), Between.x),
					Between.y);
}

/** Billows of several sizes, each half as large and half as strong as the one before: 0 to 1, 0.5 on average. */
float GetBillows(glm::vec2 Point, int32 NumSizes)
{
	float Sum = 0.0f;
	float Strength = 0.5f;
	for (int32 Index = 0; Index < NumSizes; ++Index)
	{
		Sum += GetSmoothNoise(Point) * Strength;
		Strength *= 0.5f;
		// Not twice, or the grids would lie on each other.
		Point = Point * 2.03f + 17.3f;
	}
	// All strengths together: a half, a quarter and so on.
	return Sum / (1.0f - 2.0f * Strength);
}
} // namespace

FImageData MakeParticleDot()
{
	constexpr uint32 Size = 64;
	FImageData Image = FImageData::CreateSolid(Size, Size, FColor8{255, 255, 255, 0});
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			const glm::vec2 Point = (glm::vec2(X, Y) + 0.5f) / static_cast<float>(Size) * 2.0f - 1.0f;
			// Without a visible edge, and no line where it ends.
			const float Inside = std::max(1.0f - glm::dot(Point, Point), 0.0f);
			Image.SetPixel(X, Y, FColor8{255, 255, 255, static_cast<uint8>(Inside * Inside * 255.0f + 0.5f)});
		}
	}
	return Image;
}

FImageData MakeSmokePuffs()
{
	constexpr uint32 PuffSize = 128;
	FImageData Image = FImageData::CreateSolid(2 * PuffSize, 2 * PuffSize, FColor8{255, 255, 255, 0});
	for (uint32 Y = 0; Y < Image.Height; ++Y)
	{
		for (uint32 X = 0; X < Image.Width; ++X)
		{
			const glm::uvec2 Puff(X / PuffSize, Y / PuffSize);
			const glm::vec2 Point =
				(glm::vec2(X % PuffSize, Y % PuffSize) + 0.5f) / static_cast<float>(PuffSize) * 2.0f - 1.0f;
			const float Inside = 1.0f - glm::length(Point);
			if (Inside <= 0.0f)
			{
				continue;
			}
			// Each puff is another place of the same clouds.
			const glm::vec2 Place = glm::vec2(Puff) * 40.0f + Point * 2.5f + 20.0f;
			// The billows eat into it from outside, and nothing is left at the edge of its picture.
			const float Thickness = Inside * 2.2f + (GetBillows(Place, 4) - 0.62f) * 1.6f;
			const float Density = glm::smoothstep(0.0f, 1.0f, Thickness) * glm::smoothstep(0.0f, 0.25f, Inside);
			const float Brightness = 0.78f + 0.22f * GetBillows(Place + 7.7f, 2);
			const uint8 Grey = static_cast<uint8>(Brightness * 255.0f + 0.5f);
			Image.SetPixel(X, Y, FColor8{Grey, Grey, Grey, static_cast<uint8>(Density * 255.0f + 0.5f)});
		}
	}
	return Image;
}
