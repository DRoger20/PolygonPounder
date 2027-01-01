#include "Core/Landscape.h"

#include "Core/Assert.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace
{
constexpr int32 TileQuads = static_cast<int32>(LandscapeTileQuads);
constexpr int32 TileSamples = static_cast<int32>(LandscapeTileSamples);
constexpr size_t NumTileSamples = static_cast<size_t>(LandscapeTileSamples) * LandscapeTileSamples;

size_t GetTileIndex(int32 X, int32 Z)
{
	return static_cast<size_t>(Z) * LandscapeTileSamples + static_cast<size_t>(X);
}

/**
 * The height in a square of the grid, whose corners are A at 0, 0, B at 1, 0, C at 0, 1 and D at 1, 1. It is two
 * triangles that meet on the line from A to D.
 */
float GetHeightInQuad(float A, float B, float C, float D, float X, float Z)
{
	return X > Z ? A + (B - A) * X + (D - B) * Z : A + (D - C) * X + (C - A) * Z;
}

/** How far a tile drawn with every Step-th sample is from one with all of them. */
float MeasureError(const std::vector<float>& Heights, int32 Step)
{
	float Error = 0.0f;
	for (int32 Z = 0; Z < TileSamples; ++Z)
	{
		const int32 Z0 = std::min(Z / Step * Step, TileQuads - Step);
		for (int32 X = 0; X < TileSamples; ++X)
		{
			const int32 X0 = std::min(X / Step * Step, TileQuads - Step);
			const float Height = GetHeightInQuad(Heights[GetTileIndex(X0, Z0)],
												 Heights[GetTileIndex(X0 + Step, Z0)],
												 Heights[GetTileIndex(X0, Z0 + Step)],
												 Heights[GetTileIndex(X0 + Step, Z0 + Step)],
												 static_cast<float>(X - X0) / static_cast<float>(Step),
												 static_cast<float>(Z - Z0) / static_cast<float>(Step));
			Error = std::max(Error, std::abs(Height - Heights[GetTileIndex(X, Z)]));
		}
	}
	return Error;
}

/** What a tile knows of itself besides its samples. */
void MeasureTile(FLandscapeTile& Tile)
{
	const auto [Min, Max] = std::minmax_element(Tile.Heights.begin(), Tile.Heights.end());
	Tile.MinHeight = *Min;
	Tile.MaxHeight = *Max;
	Tile.Errors.fill(0.0f);
	if (Tile.MinHeight < Tile.MaxHeight)
	{
		for (uint32 Level = 1; Level < NumLandscapeLevels; ++Level)
		{
			Tile.Errors[Level] = std::max(Tile.Errors[Level - 1], MeasureError(Tile.Heights, 1 << Level));
		}
	}
}

/** Where a line enters and leaves the space between two planes that are square to an axis. */
bool ClipToSlab(float Origin, float Direction, float Min, float Max, float& Near, float& Far)
{
	if (std::abs(Direction) < 1e-9f)
	{
		return Origin >= Min && Origin <= Max;
	}
	const float A = (Min - Origin) / Direction;
	const float B = (Max - Origin) / Direction;
	Near = std::max(Near, std::min(A, B));
	Far = std::min(Far, std::max(A, B));
	return Near <= Far;
}
} // namespace

bool FLandscapeSize::IsValid() const
{
	return TilesX >= 1 && TilesX <= MaxLandscapeTiles && TilesZ >= 1 && TilesZ <= MaxLandscapeTiles &&
		   std::isfinite(Spacing) && Spacing >= 0.01f && Spacing <= 1000.0f;
}

std::shared_ptr<const FLandscape> FLandscape::MakeFlat(const FLandscapeSize& Size)
{
	PP_CHECKF(Size.IsValid(), "A landscape of a size that there is not");
	const auto Tile = std::make_shared<FLandscapeTile>();
	Tile->Heights.assign(NumTileSamples, 0.0f);
	Tile->Normals.assign(NumTileSamples, glm::vec3(0.0f, 1.0f, 0.0f));
	Tile->Layers.assign(NumTileSamples, glm::u8vec4(255, 0, 0, 0));
	const auto Landscape = std::make_shared<FLandscape>();
	Landscape->Size = Size;
	Landscape->Tiles.assign(static_cast<size_t>(Size.TilesX) * Size.TilesZ, Tile);
	return Landscape;
}

glm::ivec2 FLandscape::GetNumSamples() const
{
	return glm::ivec2(Size.TilesX, Size.TilesZ) * TileQuads + 1;
}

glm::vec2 FLandscape::GetExtent() const
{
	return glm::vec2(Size.TilesX, Size.TilesZ) * static_cast<float>(TileQuads) * Size.Spacing;
}

FBounds FLandscape::GetBounds() const
{
	const glm::vec2 Half = 0.5f * GetExtent();
	float Min = std::numeric_limits<float>::max();
	float Max = std::numeric_limits<float>::lowest();
	for (const std::shared_ptr<const FLandscapeTile>& Tile : Tiles)
	{
		Min = std::min(Min, Tile->MinHeight);
		Max = std::max(Max, Tile->MaxHeight);
	}
	return FBounds{glm::vec3(-Half.x, Min, -Half.y), glm::vec3(Half.x, Max, Half.y)};
}

const std::shared_ptr<const FLandscapeTile>& FLandscape::GetTile(uint32 X, uint32 Z) const
{
	PP_CHECKF(X < Size.TilesX && Z < Size.TilesZ, "A tile that the landscape does not have");
	return Tiles[static_cast<size_t>(Z) * Size.TilesX + X];
}

glm::vec2 FLandscape::GetTileOrigin(uint32 X, uint32 Z) const
{
	return GetPlace(static_cast<int32>(X) * TileQuads, static_cast<int32>(Z) * TileQuads);
}

std::pair<const FLandscapeTile*, size_t> FLandscape::FindSample(int32 X, int32 Z) const
{
	const uint32 TileX = std::min(static_cast<uint32>(X / TileQuads), Size.TilesX - 1);
	const uint32 TileZ = std::min(static_cast<uint32>(Z / TileQuads), Size.TilesZ - 1);
	return {Tiles[static_cast<size_t>(TileZ) * Size.TilesX + TileX].get(),
			GetTileIndex(X - static_cast<int32>(TileX) * TileQuads, Z - static_cast<int32>(TileZ) * TileQuads)};
}

float FLandscape::GetHeightAt(int32 X, int32 Z) const
{
	const auto [Tile, Index] = FindSample(X, Z);
	return Tile->Heights[Index];
}

glm::u8vec4 FLandscape::GetLayersAt(int32 X, int32 Z) const
{
	const auto [Tile, Index] = FindSample(X, Z);
	return Tile->Layers[Index];
}

const glm::vec3& FLandscape::GetNormalAt(int32 X, int32 Z) const
{
	const auto [Tile, Index] = FindSample(X, Z);
	return Tile->Normals[Index];
}

glm::vec2 FLandscape::GetPlace(int32 X, int32 Z) const
{
	return glm::vec2(X, Z) * Size.Spacing - 0.5f * GetExtent();
}

glm::vec2 FLandscape::GetSampleAt(const glm::vec2& Place) const
{
	return (Place + 0.5f * GetExtent()) / Size.Spacing;
}

std::optional<float> FLandscape::GetHeight(const glm::vec2& Place) const
{
	const glm::vec2 Sample = GetSampleAt(Place);
	const glm::ivec2 Last = GetNumSamples() - 1;
	// Written so that NaN fails.
	if (!(Sample.x >= 0.0f && Sample.y >= 0.0f && Sample.x <= static_cast<float>(Last.x) &&
		  Sample.y <= static_cast<float>(Last.y)))
	{
		return std::nullopt;
	}
	const glm::ivec2 First = glm::min(glm::ivec2(Sample), Last - 1);
	const glm::vec2 Part = Sample - glm::vec2(First);
	return GetHeightInQuad(GetHeightAt(First.x, First.y),
						   GetHeightAt(First.x + 1, First.y),
						   GetHeightAt(First.x, First.y + 1),
						   GetHeightAt(First.x + 1, First.y + 1),
						   Part.x,
						   Part.y);
}

std::optional<FLandscapeHit>
FLandscape::Raycast(const glm::vec3& Origin, const glm::vec3& Direction, float MaxDistance) const
{
	const FBounds Bounds = GetBounds();
	float Near = 0.0f;
	float Far = MaxDistance;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		// A little room, or flat ground would have no inside.
		const float Room = Axis == 1 ? 1e-3f * Size.Spacing : 0.0f;
		if (!ClipToSlab(Origin[Axis], Direction[Axis], Bounds.Min[Axis] - Room, Bounds.Max[Axis] + Room, Near, Far))
		{
			return std::nullopt;
		}
	}
	// From square to square of the grid, along the line.
	const glm::ivec2 NumQuads = GetNumSamples() - 1;
	const glm::vec3 Entry = Origin + Direction * Near;
	glm::ivec2 Quad =
		glm::clamp(glm::ivec2(glm::floor(GetSampleAt(glm::vec2(Entry.x, Entry.z)))), glm::ivec2(0), NumQuads - 1);
	const glm::vec2 Along(Direction.x, Direction.z);
	glm::ivec2 Step(0);
	glm::vec2 Next(std::numeric_limits<float>::infinity());
	glm::vec2 PerQuad(std::numeric_limits<float>::infinity());
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		if (std::abs(Along[Axis]) > 1e-9f)
		{
			Step[Axis] = Along[Axis] > 0.0f ? 1 : -1;
			const glm::vec2 Edge = GetPlace(Quad.x + (Step.x > 0 ? 1 : 0), Quad.y + (Step.y > 0 ? 1 : 0));
			Next[Axis] = (Edge[Axis] - (Axis == 0 ? Origin.x : Origin.z)) / Along[Axis];
			PerQuad[Axis] = Size.Spacing / std::abs(Along[Axis]);
		}
	}
	while (true)
	{
		const glm::vec2 Corner = GetPlace(Quad.x, Quad.y);
		const float S = Size.Spacing;
		const glm::vec3 A(Corner.x, GetHeightAt(Quad.x, Quad.y), Corner.y);
		const glm::vec3 B(Corner.x + S, GetHeightAt(Quad.x + 1, Quad.y), Corner.y);
		const glm::vec3 C(Corner.x, GetHeightAt(Quad.x, Quad.y + 1), Corner.y + S);
		const glm::vec3 D(Corner.x + S, GetHeightAt(Quad.x + 1, Quad.y + 1), Corner.y + S);
		std::optional<FLandscapeHit> Best;
		for (const bool bFirst : {true, false})
		{
			// Both counter-clockwise seen from above.
			const glm::vec3 Normal = bFirst ? glm::cross(D - A, B - A) : glm::cross(C - A, D - A);
			const float Towards = glm::dot(Direction, Normal);
			if (Towards >= 0.0f)
			{
				continue;
			}
			const float Distance = glm::dot(A - Origin, Normal) / Towards;
			const glm::vec3 Position = Origin + Direction * Distance;
			const glm::vec2 Part = (glm::vec2(Position.x, Position.z) - Corner) / S;
			constexpr float Slack = 1e-4f;
			const bool bInside = bFirst ? Part.y >= -Slack && Part.x <= 1.0f + Slack && Part.x >= Part.y - Slack
										: Part.x >= -Slack && Part.y <= 1.0f + Slack && Part.y >= Part.x - Slack;
			if (bInside && Distance >= 0.0f && Distance <= MaxDistance && (!Best || Distance < Best->Distance))
			{
				Best = FLandscapeHit{Distance, Position, glm::normalize(Normal)};
			}
		}
		if (Best)
		{
			return Best;
		}
		const int32 Axis = Next.x < Next.y ? 0 : 1;
		if (!(Next[Axis] <= Far))
		{
			return std::nullopt;
		}
		Quad[Axis] += Step[Axis];
		Next[Axis] += PerQuad[Axis];
		if (Quad[Axis] < 0 || Quad[Axis] >= NumQuads[Axis])
		{
			return std::nullopt;
		}
	}
}

FLandscapePatch FLandscape::Read(const glm::ivec2& First, const glm::ivec2& Count) const
{
	FLandscapePatch Patch;
	const glm::ivec2 From = glm::max(First, glm::ivec2(0));
	const glm::ivec2 To = glm::min(First + Count, GetNumSamples());
	Patch.First = From;
	Patch.Count = glm::max(To - From, glm::ivec2(0));
	if (Patch.IsEmpty())
	{
		Patch.Count = glm::ivec2(0);
		return Patch;
	}
	Patch.Heights.reserve(static_cast<size_t>(Patch.Count.x) * static_cast<size_t>(Patch.Count.y));
	Patch.Layers.reserve(Patch.Heights.capacity());
	for (int32 Z = From.y; Z < To.y; ++Z)
	{
		for (int32 X = From.x; X < To.x; ++X)
		{
			Patch.Heights.push_back(GetHeightAt(X, Z));
			Patch.Layers.push_back(GetLayersAt(X, Z));
		}
	}
	return Patch;
}

std::shared_ptr<const FLandscape> FLandscape::With(const FLandscapePatch& Patch) const
{
	const auto Result = std::make_shared<FLandscape>(*this);
	if (Patch.IsEmpty())
	{
		return Result;
	}
	// The normals of the samples around it change too, and those at the edge of a tile belong to its neighbours as
	// well.
	const glm::ivec2 From = glm::max(Patch.First - 1, glm::ivec2(0));
	const glm::ivec2 To = glm::min(Patch.First + Patch.Count, GetNumSamples() - 1);
	const glm::ivec2 LastTile = glm::ivec2(Size.TilesX, Size.TilesZ) - 1;
	const glm::ivec2 FromTile = glm::min(glm::max(From - 1, glm::ivec2(0)) / TileQuads, LastTile);
	const glm::ivec2 ToTile = glm::min(To / TileQuads, LastTile);
	std::vector<std::pair<glm::ivec2, std::shared_ptr<FLandscapeTile>>> Changed;
	for (int32 TileZ = FromTile.y; TileZ <= ToTile.y; ++TileZ)
	{
		for (int32 TileX = FromTile.x; TileX <= ToTile.x; ++TileX)
		{
			const glm::ivec2 Start = glm::ivec2(TileX, TileZ) * TileQuads;
			std::shared_ptr<const FLandscapeTile>& Slot =
				Result->Tiles[static_cast<size_t>(TileZ) * Size.TilesX + static_cast<size_t>(TileX)];
			auto Tile = std::make_shared<FLandscapeTile>(*Slot);
			const glm::ivec2 First = glm::max(Patch.First, Start);
			const glm::ivec2 Last = glm::min(Patch.First + Patch.Count - 1, Start + TileQuads);
			for (int32 Z = First.y; Z <= Last.y; ++Z)
			{
				for (int32 X = First.x; X <= Last.x; ++X)
				{
					const size_t Index = GetTileIndex(X - Start.x, Z - Start.y);
					Tile->Heights[Index] = Patch.Heights[Patch.GetIndex(X, Z)];
					Tile->Layers[Index] = Patch.Layers[Patch.GetIndex(X, Z)];
				}
			}
			MeasureTile(*Tile);
			Changed.emplace_back(Start, Tile);
			Slot = std::move(Tile);
		}
	}
	const glm::ivec2 LastSample = GetNumSamples() - 1;
	for (const auto& [Start, Tile] : Changed)
	{
		const glm::ivec2 First = glm::max(From, Start);
		const glm::ivec2 Last = glm::min(To, Start + TileQuads);
		for (int32 Z = First.y; Z <= Last.y; ++Z)
		{
			for (int32 X = First.x; X <= Last.x; ++X)
			{
				const int32 Left = std::max(X - 1, 0);
				const int32 Right = std::min(X + 1, LastSample.x);
				const int32 Back = std::max(Z - 1, 0);
				const int32 Front = std::min(Z + 1, LastSample.y);
				const float SlopeX = (Result->GetHeightAt(Right, Z) - Result->GetHeightAt(Left, Z)) /
									 (static_cast<float>(Right - Left) * Size.Spacing);
				const float SlopeZ = (Result->GetHeightAt(X, Front) - Result->GetHeightAt(X, Back)) /
									 (static_cast<float>(Front - Back) * Size.Spacing);
				Tile->Normals[GetTileIndex(X - Start.x, Z - Start.y)] =
					glm::normalize(glm::vec3(-SlopeX, 1.0f, -SlopeZ));
			}
		}
	}
	return Result;
}

uint32 GetLandscapeSkirtSample(uint32 Index)
{
	// Around the tile counter-clockwise, seen from above: along its back (Z 0) from X 0, and so on.
	const int32 Along = static_cast<int32>(Index % LandscapeTileSamples);
	switch (Index / LandscapeTileSamples)
	{
		case 0:
			return static_cast<uint32>(GetTileIndex(TileQuads - Along, 0));
		case 1:
			return static_cast<uint32>(GetTileIndex(0, Along));
		case 2:
			return static_cast<uint32>(GetTileIndex(Along, TileQuads));
		default:
			return static_cast<uint32>(GetTileIndex(TileQuads, TileQuads - Along));
	}
}

const std::array<std::vector<uint32>, NumLandscapeLevels>& GetLandscapeTileIndices()
{
	static const std::array<std::vector<uint32>, NumLandscapeLevels> Levels = []()
	{
		std::array<std::vector<uint32>, NumLandscapeLevels> Result;
		for (uint32 Level = 0; Level < NumLandscapeLevels; ++Level)
		{
			std::vector<uint32>& Indices = Result[Level];
			const int32 Step = 1 << Level;
			for (int32 Z = 0; Z < TileQuads; Z += Step)
			{
				for (int32 X = 0; X < TileQuads; X += Step)
				{
					const uint32 A = static_cast<uint32>(GetTileIndex(X, Z));
					const uint32 B = static_cast<uint32>(GetTileIndex(X + Step, Z));
					const uint32 C = static_cast<uint32>(GetTileIndex(X, Z + Step));
					const uint32 D = static_cast<uint32>(GetTileIndex(X + Step, Z + Step));
					Indices.insert(Indices.end(), {A, D, B, A, C, D});
				}
			}
			for (uint32 Edge = 0; Edge < 4; ++Edge)
			{
				for (uint32 Along = 0; Along < LandscapeTileQuads; Along += static_cast<uint32>(Step))
				{
					const uint32 From = Edge * LandscapeTileSamples + Along;
					const uint32 To = From + static_cast<uint32>(Step);
					const uint32 Skirt = static_cast<uint32>(NumTileSamples);
					const uint32 A = GetLandscapeSkirtSample(From);
					const uint32 B = GetLandscapeSkirtSample(To);
					Indices.insert(Indices.end(), {A, Skirt + From, B, B, Skirt + From, Skirt + To});
				}
			}
		}
		return Result;
	}();
	return Levels;
}

float GetLandscapeSkirtDepth(const FLandscapeTile& Tile, float Spacing)
{
	// Two neighbours are never farther apart than both are from the real ground, on an edge that they share.
	return 2.0f * Tile.Errors.back() + 0.05f * Spacing;
}
