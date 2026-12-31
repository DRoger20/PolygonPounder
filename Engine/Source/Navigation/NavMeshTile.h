#pragma once

// Private to the navigation module: how a piece of a nav mesh is made (Recast).

#include "Core/CoreTypes.h"
#include "Core/MeshData.h"
#include "Core/NavigationTypes.h"
#include "Core/PhysicsTypes.h"

#include <glm/glm.hpp>

#include <vector>

/** What characters walk on and around. */
struct FNavObstacle
{
	FColliderSurface Surface;
	FBounds Bounds;
};

/** A box in which there is a nav mesh. */
struct FNavVolume
{
	/** To the space where the box is upright around the origin. */
	glm::mat4 WorldToBox{1.0f};
	glm::vec3 HalfSize{0.0f};
	/** Around the box, in world space. */
	FBounds Bounds;
};

/**
 * How finely the scene is looked at. Recast sees it as columns of cells, and the nav mesh is made in square tiles of
 * them, so that a change costs no more than the tiles it is in.
 */
struct FNavMeshGrid
{
	FNavMeshGrid() = default;
	FNavMeshGrid(const FNavAgent& Agent, const FBounds& Bounds);

	/** Metres along X and Z that a tile covers. */
	float GetTileSize() const { return CellSize * static_cast<float>(TileCells); }
	/** Metres around a tile that have a say in it: what is there keeps characters away. */
	float GetBorder() const { return CellSize * static_cast<float>(BorderCells); }

	static constexpr int32 TileCells = 96;

	float CellSize = 0.0f;
	/** The cells that characters stay away from walls. */
	int32 RadiusCells = 0;
	int32 BorderCells = 0;
	/** The corner of the first tile, X and Z. */
	glm::vec2 Origin{0.0f};
	glm::ivec2 NumTiles{0};
};

/** A tile as Detour loads it, to be freed by it (dtFree); without Data, there is nowhere to walk in it. */
struct FNavTileData
{
	unsigned char* Data = nullptr;
	int32 Size = 0;
};

/** Makes a tile. Obstacles are all that have a say in it, and may be more. Any thread can. */
FNavTileData BuildNavMeshTile(const FNavMeshGrid& Grid,
							  const FNavAgent& Agent,
							  const glm::ivec2& Tile,
							  const std::vector<const FNavObstacle*>& Obstacles,
							  const std::vector<FNavVolume>& Volumes);
