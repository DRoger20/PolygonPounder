#include "Core/LandscapeTools.h"

#include "Core/Assert.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
/** Keeps ground where numbers and physics are good, whatever a brush does. */
constexpr float MaxLandscapeHeight = 10000.0f;

/** A number from -1 to 1 for a point of a grid, which looks random. */
float GetGridNoise(int32 X, int32 Z, uint32 Seed)
{
	uint32 Value = static_cast<uint32>(X) * 0x8DA6B343u + static_cast<uint32>(Z) * 0xD8163841u + Seed * 0xCB1AB31Fu;
	Value = (Value ^ (Value >> 16)) * 0x7FEB352Du;
	Value = (Value ^ (Value >> 15)) * 0x846CA68Bu;
	Value ^= Value >> 16;
	return static_cast<float>(Value >> 8) / static_cast<float>(1u << 23) - 1.0f;
}

/** Smooth noise, about one hill to each unit. */
float GetSmoothNoise(const glm::vec2& Point, uint32 Seed)
{
	const glm::vec2 Floor = glm::floor(Point);
	const glm::ivec2 Cell(Floor);
	const glm::vec2 Part = Point - Floor;
	// Flat where the cells meet, twice, so that the light on it has no edges there.
	const glm::vec2 T = Part * Part * Part * (Part * (Part * 6.0f - 15.0f) + 10.0f);
	return glm::mix(glm::mix(GetGridNoise(Cell.x, Cell.y, Seed), GetGridNoise(Cell.x + 1, Cell.y, Seed), T.x),
					glm::mix(GetGridNoise(Cell.x, Cell.y + 1, Seed), GetGridNoise(Cell.x + 1, Cell.y + 1, Seed), T.x),
					T.y);
}

/** Hills with smaller ones on them, from -1 to 1. */
float GetHills(const glm::vec2& Point, uint32 Seed)
{
	constexpr int32 NumOctaves = 5;
	float Sum = 0.0f;
	float Weight = 0.5f;
	glm::vec2 Place = Point;
	for (uint32 Octave = 0; Octave < NumOctaves; ++Octave)
	{
		Sum += Weight * GetSmoothNoise(Place, Seed + Octave);
		Weight *= 0.5f;
		// Turned, or the cells of all of them would be in line.
		Place = glm::vec2(1.6f * Place.x + 1.2f * Place.y, 1.6f * Place.y - 1.2f * Place.x);
	}
	return Sum;
}

/** More of one layer, and less of the others for it, so that they add up to 255 still. */
glm::u8vec4 PaintLayers(const glm::u8vec4& Layers, uint32 Layer, float Part)
{
	const int32 Old = Layers[static_cast<glm::length_t>(Layer)];
	const int32 New =
		std::clamp(static_cast<int32>(std::ceil(glm::mix(static_cast<float>(Old), 255.0f, Part))), Old, 255);
	if (New == Old)
	{
		return Layers;
	}
	glm::u8vec4 Result(0);
	int32 Left = 255 - New;
	int32 OthersBefore = 255 - Old;
	for (glm::length_t Index = 0; Index < 4; ++Index)
	{
		if (Index == static_cast<glm::length_t>(Layer) || OthersBefore <= 0)
		{
			continue;
		}
		const int32 Before = std::min(static_cast<int32>(Layers[Index]), OthersBefore);
		// What is left is shared out among those that come, so nothing gets lost in rounding.
		const int32 Share = (Before * Left + OthersBefore / 2) / OthersBefore;
		Result[Index] = static_cast<uint8>(Share);
		Left -= Share;
		OthersBefore -= Before;
	}
	Result[static_cast<glm::length_t>(Layer)] = static_cast<uint8>(New + Left);
	return Result;
}

/** Where a place is along a way. */
struct FNearestOnWay
{
	float Distance = 0.0f;
	/** In metres from the way's beginning. */
	float Along = 0.0f;
};

FNearestOnWay FindNearestOnWay(std::span<const glm::vec2> Way, const glm::vec2& Place)
{
	FNearestOnWay Nearest{glm::distance(Way.front(), Place), 0.0f};
	float Before = 0.0f;
	for (size_t Index = 1; Index < Way.size(); ++Index)
	{
		const glm::vec2 Line = Way[Index] - Way[Index - 1];
		const float Length = glm::length(Line);
		if (Length > 0.0f)
		{
			const float Along = glm::clamp(glm::dot(Place - Way[Index - 1], Line / Length), 0.0f, Length);
			const float Distance = glm::distance(Way[Index - 1] + Line / Length * Along, Place);
			if (Distance < Nearest.Distance)
			{
				Nearest = {Distance, Before + Along};
			}
		}
		Before += Length;
	}
	return Nearest;
}
} // namespace

float GetBrushStrength(const FLandscapeBrush& Brush, float Distance)
{
	if (!(Distance < Brush.Radius))
	{
		return 0.0f;
	}
	const float Fade = glm::clamp(Brush.Falloff, 0.0f, 1.0f) * Brush.Radius;
	const float Part = Fade > 0.0f ? glm::clamp((Brush.Radius - Distance) / Fade, 0.0f, 1.0f) : 1.0f;
	return Part * Part * (3.0f - 2.0f * Part);
}

std::shared_ptr<const FLandscape>
ApplyLandscapeBrush(const FLandscape& Landscape, const FLandscapeBrush& Brush, const glm::vec2& Place)
{
	return ApplyLandscapeBrush(Landscape, Brush, std::span(&Place, 1));
}

std::shared_ptr<const FLandscape>
ApplyLandscapeBrush(const FLandscape& Landscape, const FLandscapeBrush& Brush, std::span<const glm::vec2> Way)
{
	const float Spacing = Landscape.GetSize().Spacing;
	const float EndHeight = Brush.EndHeight.value_or(Brush.Height);
	const bool bFinite =
		std::isfinite(Brush.Amount) && std::isfinite(Brush.Height) && std::isfinite(EndHeight) &&
		std::all_of(Way.begin(),
					Way.end(),
					[](const glm::vec2& Place) { return std::isfinite(Place.x) && std::isfinite(Place.y); });
	if (Way.empty() || !bFinite || !(Brush.Radius > 0.0f))
	{
		return nullptr;
	}
	glm::vec2 Min = Way.front();
	glm::vec2 Max = Way.front();
	float WayLength = 0.0f;
	for (size_t Index = 1; Index < Way.size(); ++Index)
	{
		Min = glm::min(Min, Way[Index]);
		Max = glm::max(Max, Way[Index]);
		WayLength += glm::distance(Way[Index - 1], Way[Index]);
	}
	// One beside the landscape at most, as numbers of samples have to fit an int.
	const glm::ivec2 LastSample = Landscape.GetNumSamples() - 1;
	const glm::vec2 Beside = glm::vec2(LastSample) + 1.0f;
	const glm::ivec2 First(glm::clamp(glm::ceil(Landscape.GetSampleAt(Min - Brush.Radius)), glm::vec2(-1.0f), Beside));
	const glm::ivec2 Last(glm::clamp(glm::floor(Landscape.GetSampleAt(Max + Brush.Radius)), glm::vec2(-1.0f), Beside));
	FLandscapePatch Patch = Landscape.Read(First, Last - First + 1);
	if (Patch.IsEmpty())
	{
		return nullptr;
	}
	const float Part = glm::clamp(Brush.Amount, 0.0f, 1.0f);
	const float MinUp = std::cos(glm::radians(glm::clamp(Brush.MaxSlope, 0.0f, 90.0f))) - 1e-4f;
	const float MaxUp = std::cos(glm::radians(glm::clamp(Brush.MinSlope, 0.0f, 90.0f))) + 1e-4f;
	// How far around a sample Smooth looks: the wider the brush, the wider the bumps that it takes away.
	const int32 Around = static_cast<int32>(glm::clamp(Brush.Radius / Spacing / 16.0f, 1.0f, 4.0f));
	bool bChanged = false;
	for (int32 Z = Patch.First.y; Z < Patch.First.y + Patch.Count.y; ++Z)
	{
		for (int32 X = Patch.First.x; X < Patch.First.x + Patch.Count.x; ++X)
		{
			const glm::vec2 Here = Landscape.GetPlace(X, Z);
			const FNearestOnWay Nearest = FindNearestOnWay(Way, Here);
			const float Strength = GetBrushStrength(Brush, Nearest.Distance);
			if (Strength <= 0.0f)
			{
				continue;
			}
			const size_t Index = Patch.GetIndex(X, Z);
			const float Old = Patch.Heights[Index];
			float New = Old;
			switch (Brush.Tool)
			{
				case ELandscapeTool::Raise:
					New = Old + Brush.Amount * Strength;
					break;
				case ELandscapeTool::Lower:
					New = Old - Brush.Amount * Strength;
					break;
				case ELandscapeTool::Smooth:
				{
					// From the landscape as it was, so it does not matter where the patch begins.
					float Sum = 0.0f;
					float Count = 0.0f;
					for (int32 BesideZ = std::max(Z - Around, 0); BesideZ <= std::min(Z + Around, LastSample.y);
						 ++BesideZ)
					{
						for (int32 BesideX = std::max(X - Around, 0); BesideX <= std::min(X + Around, LastSample.x);
							 ++BesideX)
						{
							Sum += Landscape.GetHeightAt(BesideX, BesideZ);
							Count += 1.0f;
						}
					}
					New = glm::mix(Old, Sum / Count, Part * Strength);
					break;
				}
				case ELandscapeTool::Flatten:
				{
					const float Share = WayLength > 0.0f ? Nearest.Along / WayLength : 0.0f;
					New = glm::mix(Old, glm::mix(Brush.Height, EndHeight, Share), Part * Strength);
					break;
				}
				case ELandscapeTool::Noise:
					New =
						Old + Brush.Amount * Strength * GetHills(Here / std::max(Brush.NoiseSize, Spacing), Brush.Seed);
					break;
				case ELandscapeTool::Paint:
				{
					const float Up = Landscape.GetNormalAt(X, Z).y;
					if (Up >= MinUp && Up <= MaxUp && Brush.Layer < NumLandscapeLayers)
					{
						const glm::u8vec4 Layers = PaintLayers(Patch.Layers[Index], Brush.Layer, Part * Strength);
						bChanged = bChanged || Layers != Patch.Layers[Index];
						Patch.Layers[Index] = Layers;
					}
					break;
				}
			}
			New = glm::clamp(New, -MaxLandscapeHeight, MaxLandscapeHeight);
			bChanged = bChanged || New != Old;
			Patch.Heights[Index] = New;
		}
	}
	return bChanged ? Landscape.With(Patch) : nullptr;
}

std::shared_ptr<const FLandscape>
ImportLandscapeHeights(const FLandscape& Landscape, const FHeightImage& Image, float MinHeight, float MaxHeight)
{
	PP_CHECKF(Image.IsValid(), "A picture of heights without pixels");
	const glm::ivec2 NumSamples = Landscape.GetNumSamples();
	FLandscapePatch Patch = Landscape.Read(glm::ivec2(0), NumSamples);
	const glm::ivec2 LastPixel = glm::ivec2(Image.Width, Image.Height) - 1;
	const glm::vec2 PixelsPerSample = glm::vec2(LastPixel) / glm::vec2(NumSamples - 1);
	const auto GetPixel = [&Image](int32 X, int32 Y)
	{ return Image.Values[static_cast<size_t>(Y) * Image.Width + static_cast<size_t>(X)]; };
	for (int32 Z = 0; Z < NumSamples.y; ++Z)
	{
		for (int32 X = 0; X < NumSamples.x; ++X)
		{
			const glm::vec2 Pixel = glm::vec2(X, Z) * PixelsPerSample;
			const glm::ivec2 First = glm::min(glm::ivec2(Pixel), LastPixel);
			const glm::ivec2 Second = glm::min(First + 1, LastPixel);
			const glm::vec2 Part = Pixel - glm::vec2(First);
			const float Value = glm::mix(glm::mix(GetPixel(First.x, First.y), GetPixel(Second.x, First.y), Part.x),
										 glm::mix(GetPixel(First.x, Second.y), GetPixel(Second.x, Second.y), Part.x),
										 Part.y);
			Patch.Heights[Patch.GetIndex(X, Z)] =
				glm::clamp(glm::mix(MinHeight, MaxHeight, Value), -MaxLandscapeHeight, MaxLandscapeHeight);
		}
	}
	return Landscape.With(Patch);
}
