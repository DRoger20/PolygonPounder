#pragma once

#include "Core/CoreTypes.h"
#include "Core/MeshData.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

/** Squares along each side of a tile of a landscape, and samples: neighbours share the ones on their edge. */
inline constexpr uint32 LandscapeTileQuads = 64;
inline constexpr uint32 LandscapeTileSamples = LandscapeTileQuads + 1;
/** The most tiles along a side. Worlds that are larger have several landscapes. */
inline constexpr uint32 MaxLandscapeTiles = 32;
/** How many kinds of ground one landscape has: grass, rock and so on. */
inline constexpr uint32 NumLandscapeLayers = 4;
/** A tile is drawn with all its samples, or every second, fourth and so on. */
inline constexpr uint32 NumLandscapeLevels = 5;

struct FLandscapeSize
{
	uint32 TilesX = 8;
	uint32 TilesZ = 8;
	/** Metres from sample to sample. */
	float Spacing = 1.0f;

	bool operator==(const FLandscapeSize&) const = default;

	/** True if a landscape can have this size. */
	bool IsValid() const;
};

/** A square of the ground. It never changes, so that landscapes can share those that are the same. */
struct FLandscapeTile
{
	/** LandscapeTileSamples rows of as many samples each, along X, the rows along Z. In metres. */
	std::vector<float> Heights;
	std::vector<glm::vec3> Normals;
	/** How much of each layer there is, adding up to 255. */
	std::vector<glm::u8vec4> Layers;
	/** How far the ground drawn with fewer samples is from the real one, in metres, for each level. */
	std::array<float, NumLandscapeLevels> Errors{};
	float MinHeight = 0.0f;
	float MaxHeight = 0.0f;
};

/** A rectangle of samples that was copied out of a landscape, to be changed. */
struct FLandscapePatch
{
	/** The first sample along X and Z, and how many there are. */
	glm::ivec2 First{0};
	glm::ivec2 Count{0};
	std::vector<float> Heights;
	std::vector<glm::u8vec4> Layers;

	bool IsEmpty() const { return Count.x <= 0 || Count.y <= 0; }
	size_t GetIndex(int32 X, int32 Z) const
	{
		return static_cast<size_t>(Z - First.y) * static_cast<size_t>(Count.x) + static_cast<size_t>(X - First.x);
	}
};

/** Where a line meets the ground. */
struct FLandscapeHit
{
	float Distance = 0.0f;
	glm::vec3 Position{0.0f};
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
};

/**
 * Ground as a grid of heights, with what it is made of at each (layers). Its middle is at the origin of its entity's
 * space, where everything here is. The triangles are the same for all who ask: the renderer, physics and GetHeight.
 *
 * A landscape never changes. An edit (With) makes another one, which shares all tiles that are as before: whoever keeps
 * something made from a landscape compares pointers to find out what has changed, and undoing is cheap.
 */
class FLandscape
{
public:
	/** Flat ground of the first layer at height 0. The size has to be valid. */
	static std::shared_ptr<const FLandscape> MakeFlat(const FLandscapeSize& Size);

	const FLandscapeSize& GetSize() const { return Size; }
	/** Samples along X and Z. */
	glm::ivec2 GetNumSamples() const;
	/** In metres, along X and Z. */
	glm::vec2 GetExtent() const;
	FBounds GetBounds() const;

	const std::shared_ptr<const FLandscapeTile>& GetTile(uint32 X, uint32 Z) const;
	/** The place of a tile's first sample, along X and Z. */
	glm::vec2 GetTileOrigin(uint32 X, uint32 Z) const;

	float GetHeightAt(int32 X, int32 Z) const;
	glm::u8vec4 GetLayersAt(int32 X, int32 Z) const;
	const glm::vec3& GetNormalAt(int32 X, int32 Z) const;
	/** The place of a sample, and the sample number of a place, which may be between samples or beside the landscape.
	 */
	glm::vec2 GetPlace(int32 X, int32 Z) const;
	glm::vec2 GetSampleAt(const glm::vec2& Place) const;

	/** The height of the ground at a place, or nothing beside the landscape. */
	std::optional<float> GetHeight(const glm::vec2& Place) const;
	/** Where a line meets the ground first, from above only, at most MaxDistance times Direction away from Origin. */
	std::optional<FLandscapeHit> Raycast(const glm::vec3& Origin, const glm::vec3& Direction, float MaxDistance) const;

	/** Copies samples; the part of the rectangle that is beside the landscape is left out. */
	FLandscapePatch Read(const glm::ivec2& First, const glm::ivec2& Count) const;
	/** The landscape with the samples of a patch, which Read has given, in place of its own. */
	std::shared_ptr<const FLandscape> With(const FLandscapePatch& Patch) const;

private:
	/** Which tile has a sample, and where in it: for one on an edge, the tile after it if there is one. */
	std::pair<const FLandscapeTile*, size_t> FindSample(int32 X, int32 Z) const;

	FLandscapeSize Size;
	/** Rows along X. */
	std::vector<std::shared_ptr<const FLandscapeTile>> Tiles;
};

/**
 * The triangles of a tile for each level, between its samples and the ones of its skirt: a wall down from its edges,
 * which hides the gaps to a neighbour that is drawn with another number of samples. The skirt's samples come after the
 * tile's own, four edges of LandscapeTileSamples each (GetLandscapeSkirtSample). Counter-clockwise seen from above.
 */
const std::array<std::vector<uint32>, NumLandscapeLevels>& GetLandscapeTileIndices();

/** Which of a tile's samples is above the one of its skirt with this index, from 0 to 4 * LandscapeTileSamples. */
uint32 GetLandscapeSkirtSample(uint32 Index);

/** How far down the skirt of a tile goes. */
float GetLandscapeSkirtDepth(const FLandscapeTile& Tile, float Spacing);
