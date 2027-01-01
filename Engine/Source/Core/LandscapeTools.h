#pragma once

#include "Core/ImageData.h"
#include "Core/Landscape.h"

#include <memory>
#include <optional>
#include <span>

enum class ELandscapeTool : uint8
{
	/** Up by Amount metres, and down. */
	Raise,
	Lower,
	/** Towards the mean of what is around, which takes bumps away. */
	Smooth,
	/** Towards Height. */
	Flatten,
	/** Hills and bumps, NoiseSize metres wide and up to Amount metres high, always the same ones in the same place. */
	Noise,
	/** Towards the ground being made of Layer. */
	Paint,
};

/** What changes a landscape around a place. All lengths are in the landscape's own space. */
struct FLandscapeBrush
{
	ELandscapeTool Tool = ELandscapeTool::Raise;
	float Radius = 10.0f;
	/** The part of the radius, from its edge inwards, over which the brush gets weaker, from 0 to 1. */
	float Falloff = 0.5f;
	/** For Raise, Lower and Noise metres in the middle, for the others the part of the way, from 0 to 1. */
	float Amount = 1.0f;
	/** For Flatten. */
	float Height = 0.0f;
	/** For Flatten along a way: the height at its end, to which it goes evenly from Height at its beginning. */
	std::optional<float> EndHeight = std::nullopt;
	/** For Noise. */
	float NoiseSize = 20.0f;
	uint32 Seed = 0;
	/** For Paint, from 0. */
	uint32 Layer = 0;
	/** Paint only changes ground of these slopes, in degrees, such as rock where it is steep. */
	float MinSlope = 0.0f;
	float MaxSlope = 90.0f;
};

/** How strong a brush is at a distance from its middle, from 0 to 1. */
float GetBrushStrength(const FLandscapeBrush& Brush, float Distance);

/**
 * Uses a brush once along a way: straight lines through its places along X and Z, or around the only one. Where it
 * comes by twice it is no stronger. Null if it changes nothing, such as beside the landscape.
 */
std::shared_ptr<const FLandscape>
ApplyLandscapeBrush(const FLandscape& Landscape, const FLandscapeBrush& Brush, std::span<const glm::vec2> Way);
std::shared_ptr<const FLandscape>
ApplyLandscapeBrush(const FLandscape& Landscape, const FLandscapeBrush& Brush, const glm::vec2& Place);

/**
 * A landscape with the heights of a picture, as tools for making worlds export them, stretched over all of it: black is
 * MinHeight and white MaxHeight, the picture's top at the back (-Z). Layers stay. The picture has to be valid.
 */
std::shared_ptr<const FLandscape>
ImportLandscapeHeights(const FLandscape& Landscape, const FHeightImage& Image, float MinHeight, float MaxHeight);
