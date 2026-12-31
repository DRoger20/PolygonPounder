#include "Navigation/NavMeshTile.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <Recast.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>

namespace
{
/** Frees what Recast allocates with the function that goes with it. */
template <auto Free>
struct TRecastDeleter
{
	template <typename T>
	void operator()(T* Object) const
	{
		Free(Object);
	}
};
using FHeightfieldPtr = std::unique_ptr<rcHeightfield, TRecastDeleter<rcFreeHeightField>>;
using FCompactHeightfieldPtr = std::unique_ptr<rcCompactHeightfield, TRecastDeleter<rcFreeCompactHeightfield>>;
using FContourSetPtr = std::unique_ptr<rcContourSet, TRecastDeleter<rcFreeContourSet>>;
using FPolyMeshPtr = std::unique_ptr<rcPolyMesh, TRecastDeleter<rcFreePolyMesh>>;
using FPolyMeshDetailPtr = std::unique_ptr<rcPolyMeshDetail, TRecastDeleter<rcFreePolyMeshDetail>>;

/** How many cells a length takes, for lengths that are meant to be a whole number of them. */
int32 CountCells(float Length, float CellSize)
{
	return static_cast<int32>(std::ceil(Length / CellSize - 0.01f));
}

/** The lengths of Recast's settings, in cells. */
struct FCellSettings
{
	float CellHeight = 0.0f;
	int32 Height = 0;
	int32 Climb = 0;
};

FCellSettings MakeCellSettings(const FNavMeshGrid& Grid, const FNavAgent& Agent, float TileHeight)
{
	FCellSettings Settings;
	// Heights fit in 13 bits. Only a tile with something hundreds of metres high in it is looked at less finely.
	Settings.CellHeight = std::max(Grid.CellSize * 0.25f, TileHeight / static_cast<float>(RC_SPAN_MAX_HEIGHT - 1));
	Settings.Height = std::max(CountCells(Agent.Height, Settings.CellHeight), 3);
	// From one cell to the next, a slope is a step too.
	const float SlopeStep = Grid.CellSize * std::tan(glm::radians(Agent.MaxSlope));
	Settings.Climb = CountCells(std::max(Agent.StepHeight, SlopeStep), Settings.CellHeight);
	return Settings;
}

/** Adds a mesh as the surface it is. */
void AddSurface(
	rcContext& Context, const FColliderSurface& Surface, const FNavAgent& Agent, int32 MergeHeight, rcHeightfield& Out)
{
	const int32 NumCorners = static_cast<int32>(Surface.Corners.size());
	const float* const Corners = &Surface.Corners.front().x;
	std::vector<int> Indices(Surface.Corners.size());
	std::iota(Indices.begin(), Indices.end(), 0);
	std::vector<unsigned char> Areas(Surface.Corners.size() / 3, RC_NULL_AREA);
	rcMarkWalkableTriangles(
		&Context, Agent.MaxSlope, Corners, NumCorners, Indices.data(), NumCorners / 3, Areas.data());
	rcRasterizeTriangles(&Context, Corners, Areas.data(), NumCorners / 3, Out, MergeHeight);
}

/**
 * Adds a solid shape without dents: each column of cells is full from its lowest point to its highest. Its surface
 * alone would leave room to walk around inside of it.
 */
void AddSolid(
	rcContext& Context, const FNavObstacle& Obstacle, const FNavAgent& Agent, int32 MergeHeight, rcHeightfield& Out)
{
	// The part of the tile that it is in.
	const auto ToCell = [&Out](float Position, int32 Axis)
	{ return static_cast<int32>(std::floor((Position - Out.bmin[Axis]) / Out.cs)); };
	const glm::ivec2 First(std::max(ToCell(Obstacle.Bounds.Min.x, 0), 0),
						   std::max(ToCell(Obstacle.Bounds.Min.z, 2), 0));
	const glm::ivec2 Last(std::min(ToCell(Obstacle.Bounds.Max.x, 0), Out.width - 1),
						  std::min(ToCell(Obstacle.Bounds.Max.z, 2), Out.height - 1));
	const glm::ivec2 Count = Last - First + 1;
	if (Count.x <= 0 || Count.y <= 0)
	{
		return;
	}
	const float Min[3] = {Out.bmin[0] + static_cast<float>(First.x) * Out.cs,
						  Out.bmin[1],
						  Out.bmin[2] + static_cast<float>(First.y) * Out.cs};
	const float Max[3] = {
		Min[0] + static_cast<float>(Count.x) * Out.cs, Out.bmax[1], Min[2] + static_cast<float>(Count.y) * Out.cs};
	const FHeightfieldPtr Shell(rcAllocHeightfield());
	if (!Shell || !rcCreateHeightfield(&Context, *Shell, Count.x, Count.y, Min, Max, Out.cs, Out.ch))
	{
		return;
	}
	AddSurface(Context, Obstacle.Surface, Agent, MergeHeight, *Shell);
	for (int32 Z = 0; Z < Count.y; ++Z)
	{
		for (int32 X = 0; X < Count.x; ++X)
		{
			const rcSpan* const Lowest = Shell->spans[X + Z * Count.x];
			if (Lowest == nullptr)
			{
				continue;
			}
			const rcSpan* Highest = Lowest;
			while (Highest->next != nullptr)
			{
				Highest = Highest->next;
			}
			rcAddSpan(&Context,
					  Out,
					  First.x + X,
					  First.y + Z,
					  static_cast<unsigned short>(Lowest->smin),
					  static_cast<unsigned short>(Highest->smax),
					  static_cast<unsigned char>(Highest->area),
					  MergeHeight);
		}
	}
}

bool IsInVolume(const std::vector<FNavVolume>& Volumes, const glm::vec3& Point, float Tolerance)
{
	return std::any_of(Volumes.begin(),
					   Volumes.end(),
					   [&](const FNavVolume& Volume)
					   {
						   const glm::vec3 InBox(Volume.WorldToBox * glm::vec4(Point, 1.0f));
						   return glm::all(glm::lessThanEqual(glm::abs(InBox), Volume.HalfSize + Tolerance));
					   });
}

/** Leaves only the ground inside of the boxes. */
void ClipToVolumes(const std::vector<FNavVolume>& Volumes, rcCompactHeightfield& Field)
{
	for (int32 Z = 0; Z < Field.height; ++Z)
	{
		for (int32 X = 0; X < Field.width; ++X)
		{
			const rcCompactCell& Cell = Field.cells[X + Z * Field.width];
			const uint32 First = Cell.index;
			const uint32 End = First + Cell.count;
			for (uint32 Index = First; Index < End; ++Index)
			{
				const glm::vec3 Point(Field.bmin[0] + (static_cast<float>(X) + 0.5f) * Field.cs,
									  Field.bmin[1] + static_cast<float>(Field.spans[Index].y) * Field.ch,
									  Field.bmin[2] + (static_cast<float>(Z) + 0.5f) * Field.cs);
				// Ground at the very bottom of a box counts, though cells round it up or down.
				if (Field.areas[Index] != RC_NULL_AREA && !IsInVolume(Volumes, Point, 2.0f * Field.ch))
				{
					Field.areas[Index] = RC_NULL_AREA;
				}
			}
		}
	}
}
} // namespace

FNavMeshGrid::FNavMeshGrid(const FNavAgent& Agent, const FBounds& Bounds)
{
	// A door is blocked for a character that it has room for once the room to spare is less than two cells.
	RadiusCells = 3;
	CellSize = Agent.Radius / static_cast<float>(RadiusCells);
	// What Recast needs around a tile to cut it as its neighbours are cut.
	BorderCells = RadiusCells + 3;
	const glm::vec2 First = glm::floor(glm::vec2(Bounds.Min.x, Bounds.Min.z) / GetTileSize());
	const glm::vec2 Last = glm::ceil(glm::vec2(Bounds.Max.x, Bounds.Max.z) / GetTileSize());
	Origin = First * GetTileSize();
	NumTiles = glm::max(glm::ivec2(Last - First), glm::ivec2(1));
}

FNavTileData BuildNavMeshTile(const FNavMeshGrid& Grid,
							  const FNavAgent& Agent,
							  const glm::ivec2& Tile,
							  const std::vector<const FNavObstacle*>& Obstacles,
							  const std::vector<FNavVolume>& Volumes)
{
	const glm::vec2 TileMin = Grid.Origin + glm::vec2(Tile) * Grid.GetTileSize();
	const glm::vec2 FieldMin = TileMin - Grid.GetBorder();
	const glm::vec2 FieldMax = TileMin + Grid.GetTileSize() + Grid.GetBorder();
	std::vector<const FNavObstacle*> Inside;
	float Lowest = 0.0f;
	float Highest = 0.0f;
	for (const FNavObstacle* Obstacle : Obstacles)
	{
		const FBounds& Bounds = Obstacle->Bounds;
		if (Obstacle->Surface.Corners.empty() || Bounds.Max.x < FieldMin.x || Bounds.Min.x > FieldMax.x ||
			Bounds.Max.z < FieldMin.y || Bounds.Min.z > FieldMax.y)
		{
			continue;
		}
		Lowest = Inside.empty() ? Bounds.Min.y : std::min(Lowest, Bounds.Min.y);
		Highest = Inside.empty() ? Bounds.Max.y : std::max(Highest, Bounds.Max.y);
		Inside.push_back(Obstacle);
	}
	if (Inside.empty())
	{
		return {};
	}

	// The scene as columns of cells that are full or empty.
	rcContext Context(false);
	const FCellSettings Cells = MakeCellSettings(Grid, Agent, Highest - Lowest);
	// Tiles count heights from a common zero, so that they meet at the same heights. It is an odd part of a cell below
	// that of the world: people put things at round heights, which must not be between two cells, where rounding would
	// make it the one in this tile and the other in the next.
	constexpr float PartOfCell = 0.37f;
	const float Bottom = (std::floor(Lowest / Cells.CellHeight) - 1.0f - PartOfCell) * Cells.CellHeight;
	const float Min[3] = {FieldMin.x, Bottom, FieldMin.y};
	const float Max[3] = {FieldMax.x, Highest + 2.0f * Cells.CellHeight, FieldMax.y};
	const int32 FieldCells = FNavMeshGrid::TileCells + 2 * Grid.BorderCells;
	const FHeightfieldPtr Solid(rcAllocHeightfield());
	if (!Solid ||
		!rcCreateHeightfield(&Context, *Solid, FieldCells, FieldCells, Min, Max, Grid.CellSize, Cells.CellHeight))
	{
		return {};
	}
	for (const FNavObstacle* Obstacle : Inside)
	{
		if (Obstacle->Surface.bConvex)
		{
			AddSolid(Context, *Obstacle, Agent, Cells.Climb, *Solid);
		}
		else
		{
			AddSurface(Context, Obstacle->Surface, Agent, Cells.Climb, *Solid);
		}
	}

	// The tops of the full ones that a character can stand on, step between and get past walls and edges on.
	rcFilterLowHangingWalkableObstacles(&Context, Cells.Climb, *Solid);
	rcFilterLedgeSpans(&Context, Cells.Height, Cells.Climb, *Solid);
	rcFilterWalkableLowHeightSpans(&Context, Cells.Height, *Solid);
	const FCompactHeightfieldPtr Ground(rcAllocCompactHeightfield());
	if (!Ground || !rcBuildCompactHeightfield(&Context, Cells.Height, Cells.Climb, *Solid, *Ground) ||
		!rcErodeWalkableArea(&Context, Grid.RadiusCells, *Ground))
	{
		return {};
	}
	ClipToVolumes(Volumes, *Ground);

	// Those, joined to polygons. Scraps of ground too small to be a place are left out, unless they go on in another
	// tile.
	constexpr int32 MinRegionCells = 4 * 4;
	constexpr int32 MergeRegionCells = 20 * 20;
	constexpr float MaxEdgeError = 1.3f;
	const int32 MaxEdgeCells = FNavMeshGrid::TileCells;
	const FContourSetPtr Contours(rcAllocContourSet());
	const FPolyMeshPtr Polygons(rcAllocPolyMesh());
	const FPolyMeshDetailPtr Detail(rcAllocPolyMeshDetail());
	if (!Contours || !Polygons || !Detail || !rcBuildDistanceField(&Context, *Ground) ||
		!rcBuildRegions(&Context, *Ground, Grid.BorderCells, MinRegionCells, MergeRegionCells) ||
		!rcBuildContours(&Context, *Ground, MaxEdgeError, MaxEdgeCells, *Contours) || Contours->nconts == 0 ||
		!rcBuildPolyMesh(&Context, *Contours, DT_VERTS_PER_POLYGON, *Polygons) || Polygons->npolys == 0 ||
		!rcBuildPolyMeshDetail(&Context, *Polygons, *Ground, Grid.CellSize * 6.0f, Cells.CellHeight * 2.0f, *Detail))
	{
		return {};
	}
	std::fill_n(Polygons->areas, Polygons->npolys, static_cast<unsigned char>(0));
	std::fill_n(Polygons->flags, Polygons->npolys, static_cast<unsigned short>(1));

	dtNavMeshCreateParams Params{};
	Params.verts = Polygons->verts;
	Params.vertCount = Polygons->nverts;
	Params.polys = Polygons->polys;
	Params.polyAreas = Polygons->areas;
	Params.polyFlags = Polygons->flags;
	Params.polyCount = Polygons->npolys;
	Params.nvp = Polygons->nvp;
	Params.detailMeshes = Detail->meshes;
	Params.detailVerts = Detail->verts;
	Params.detailVertsCount = Detail->nverts;
	Params.detailTris = Detail->tris;
	Params.detailTriCount = Detail->ntris;
	Params.walkableHeight = Agent.Height;
	Params.walkableRadius = Agent.Radius;
	Params.walkableClimb = static_cast<float>(Cells.Climb) * Cells.CellHeight;
	Params.tileX = Tile.x;
	Params.tileY = Tile.y;
	std::copy_n(Polygons->bmin, 3, Params.bmin);
	std::copy_n(Polygons->bmax, 3, Params.bmax);
	Params.cs = Grid.CellSize;
	Params.ch = Cells.CellHeight;
	Params.buildBvTree = true;
	FNavTileData Result;
	int Size = 0;
	if (!dtCreateNavMeshData(&Params, &Result.Data, &Size))
	{
		return {};
	}
	Result.Size = Size;
	return Result;
}
