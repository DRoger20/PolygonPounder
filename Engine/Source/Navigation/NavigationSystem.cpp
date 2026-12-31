#include "Navigation/NavigationSystem.h"

#include "Core/Log.h"
#include "Core/Scene.h"
#include "Navigation/NavMeshTile.h"

#include <DetourAlloc.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>

namespace
{
/** The most places a search looks at, and the longest path in polygons. */
constexpr int32 MaxSearchNodes = 16384;
/** More would take too long to make and too much memory: a square of kilometres for a character of usual size. */
constexpr int64 MaxTiles = 128 * 128;
/** What characters are at least and at most, so that the grid is no finer or coarser than makes sense. */
constexpr float MinAgentRadius = 0.05f;
constexpr float MaxAgentRadius = 50.0f;

template <auto Free>
struct TDetourDeleter
{
	template <typename T>
	void operator()(T* Object) const
	{
		Free(Object);
	}
};

bool IsFinite(const glm::vec3& Vector)
{
	return std::isfinite(Vector.x) && std::isfinite(Vector.y) && std::isfinite(Vector.z);
}

FBounds MakeBounds(const std::vector<glm::vec3>& Points)
{
	FBounds Bounds{Points.front(), Points.front()};
	for (const glm::vec3& Point : Points)
	{
		Bounds.Min = glm::min(Bounds.Min, Point);
		Bounds.Max = glm::max(Bounds.Max, Point);
	}
	return Bounds;
}

/** What a collider was like when its obstacle was made. */
struct FColliderState
{
	glm::mat4 World{1.0f};
	EColliderShape Shape = EColliderShape::Box;
	glm::vec3 HalfExtents{0.0f};
	glm::vec3 Offset{0.0f};
	uint32 MeshId = InvalidMeshId;

	bool operator==(const FColliderState&) const = default;
};

struct FObstacleRecord
{
	FColliderState State;
	FNavObstacle Obstacle;
	/** The last look at the scene that found it. */
	uint64 SeenIn = 0;
};

/** What the scene's boxes ask for. */
struct FNavMeshRequest
{
	FNavAgent Agent;
	std::vector<glm::mat4> Boxes;
	std::vector<glm::vec3> Sizes;

	bool operator==(const FNavMeshRequest&) const = default;
};

/** A place on the nav mesh. */
struct FNavPlace
{
	dtPolyRef Polygon = 0;
	glm::vec3 Location{0.0f};
};

/**
 * Finds the nearest place in a box around a point. Detour's own search (findNearestPoly) looks at the polygons whose
 * bounds touch the box, and gives places outside of it too.
 */
class FNearestPlaceSearch final : public dtPolyQuery
{
public:
	FNearestPlaceSearch(const dtNavMeshQuery& InQuery, const glm::vec3& InPoint, const glm::vec3& InHalfSize)
		: Query(InQuery), Point(InPoint), HalfSize(InHalfSize)
	{
	}

	void process(const dtMeshTile* Tile, dtPoly** Polygons, dtPolyRef* Ids, int Count) override
	{
		(void)Polygons;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			glm::vec3 Location(0.0f);
			bool bIsAbove = false;
			if (dtStatusFailed(Query.closestPointOnPoly(Ids[Index], &Point.x, &Location.x, &bIsAbove)) ||
				glm::any(glm::greaterThan(glm::abs(Location - Point), HalfSize + Tolerance)))
			{
				continue;
			}
			// The ground below one's feet is nearer than what is beside them, if it is no farther than a step.
			const float Distance = bIsAbove
									   ? std::max(std::abs(Location.y - Point.y) - Tile->header->walkableClimb, 0.0f)
									   : glm::distance(Location, Point);
			if (Nearest.Polygon == 0 || Distance < NearestDistance)
			{
				NearestDistance = Distance;
				Nearest = FNavPlace{Ids[Index], Location};
			}
		}
	}

	const FNavPlace& GetNearest() const { return Nearest; }

private:
	/** Metres that rounding may make of nothing. */
	static constexpr float Tolerance = 0.001f;

	const dtNavMeshQuery& Query;
	glm::vec3 Point;
	glm::vec3 HalfSize;
	FNavPlace Nearest;
	float NearestDistance = 0.0f;
};
} // namespace

struct FNavigationSystem::FImpl
{
	explicit FImpl(FNavigationDesc InDesc) : Desc(std::move(InDesc)), Random(Desc.RandomSeed) {}

	/** Reads the scene's boxes; warns of what does not fit together, once. */
	FNavMeshRequest ReadRequest(const FScene& Scene);
	/** Makes the obstacles match the scene's colliders, and marks the tiles where that changes something. */
	void FollowColliders(const FScene& Scene);
	/** Starts a nav mesh for the request that has no tiles yet. */
	void StartNavMesh();
	void BuildAllTiles();
	void BuildPendingTiles();
	/** Puts a tile in the place of the one that was there. */
	void ReplaceTile(const glm::ivec2& Tile, const FNavTileData& Data);
	/** Marks the tiles that something with these bounds has a say in. */
	void MarkTiles(const FBounds& Bounds);
	std::vector<const FNavObstacle*> GetObstacles() const;

	bool FindPlace(const glm::vec3& Point, const glm::vec3& Extent, FNavPlace& Out) const;
	/** A number from 0 up to 1, the same on every system. */
	float GetRandomNumber() { return static_cast<float>(Random() >> 8) / 16777216.0f; }
	void WarnOnce(const std::string& Message);

	FNavigationDesc Desc;
	std::mt19937 Random;
	std::set<std::string> Warnings;

	FNavMeshRequest Request;
	std::vector<FNavVolume> Volumes;
	FNavMeshGrid Grid;
	std::unordered_map<FEntity, FObstacleRecord> Obstacles;
	/** Row by row, as Z then X, so that they are made in the same order everywhere. */
	std::set<std::pair<int32, int32>> PendingTiles;
	uint64 NumLooks = 0;
	double SecondsUntilLook = 0.0;

	std::unique_ptr<dtNavMesh, TDetourDeleter<dtFreeNavMesh>> NavMesh;
	std::unique_ptr<dtNavMeshQuery, TDetourDeleter<dtFreeNavMeshQuery>> Query;
	dtQueryFilter Filter;
	/** What a search finds: kept, since searches are many and this is large. */
	mutable std::vector<dtPolyRef> FoundPolygons = std::vector<dtPolyRef>(static_cast<size_t>(MaxSearchNodes));
	uint32 NumTiles = 0;
	uint64 NumBuilds = 0;
};

void FNavigationSystem::FImpl::WarnOnce(const std::string& Message)
{
	if (Warnings.insert(Message).second)
	{
		PP_LOG(Navigation, Warning, "%s", Message.c_str());
	}
}

FNavMeshRequest FNavigationSystem::FImpl::ReadRequest(const FScene& Scene)
{
	const FRegistry& Registry = Scene.GetRegistry();
	std::vector<FEntity> Entities;
	Registry.ForEach<FNavMeshBoundsComponent>([&Entities](FEntity Entity, const FNavMeshBoundsComponent&)
											  { Entities.push_back(Entity); });
	// In the order of the scene, which created them in that order.
	std::sort(Entities.begin(), Entities.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	FNavMeshRequest Result;
	for (const FEntity Entity : Entities)
	{
		const FNavMeshBoundsComponent& Box = Registry.GetComponent<FNavMeshBoundsComponent>(Entity);
		const FNavAgent Agent{glm::clamp(Box.AgentRadius, MinAgentRadius, MaxAgentRadius),
							  std::max(Box.AgentHeight, MinAgentRadius),
							  glm::clamp(Box.MaxSlope, 0.0f, 85.0f),
							  std::max(Box.StepHeight, 0.0f)};
		const glm::mat4 World = Scene.GetWorldMatrix(Entity);
		const glm::vec3 Size = glm::abs(Box.Size);
		const float Volume = std::abs(glm::determinant(glm::mat3(World))) * Size.x * Size.y * Size.z;
		if (!std::isfinite(Volume) || Volume <= 0.0f || !IsFinite(glm::vec3(World[3])) ||
			!std::isfinite(Agent.Radius) || !std::isfinite(Agent.Height) || !std::isfinite(Agent.MaxSlope) ||
			!std::isfinite(Agent.StepHeight))
		{
			WarnOnce("The NavMeshBounds of '" + Registry.GetComponent<FNameComponent>(Entity).Name +
					 "' is no box with an inside, for characters of a size: it is not used");
			continue;
		}
		if (Result.Boxes.empty())
		{
			Result.Agent = Agent;
		}
		else if (Agent != Result.Agent)
		{
			WarnOnce(
				"The NavMeshBounds of '" + Registry.GetComponent<FNameComponent>(Entity).Name +
				"' is for another character than the scene's first: there is one nav mesh, and it is for that one");
		}
		Result.Boxes.push_back(World);
		Result.Sizes.push_back(Size);
	}
	return Result;
}

void FNavigationSystem::FImpl::MarkTiles(const FBounds& Bounds)
{
	const glm::vec2 First =
		(glm::vec2(Bounds.Min.x, Bounds.Min.z) - Grid.GetBorder() - Grid.Origin) / Grid.GetTileSize();
	const glm::vec2 Last =
		(glm::vec2(Bounds.Max.x, Bounds.Max.z) + Grid.GetBorder() - Grid.Origin) / Grid.GetTileSize();
	// Things can be larger than numbers of tiles go.
	const glm::vec2 Count(Grid.NumTiles);
	const glm::ivec2 From(glm::clamp(glm::floor(First), glm::vec2(0.0f), Count));
	const glm::ivec2 To(glm::clamp(glm::floor(Last), glm::vec2(-1.0f), Count - 1.0f));
	for (int32 Z = From.y; Z <= To.y; ++Z)
	{
		for (int32 X = From.x; X <= To.x; ++X)
		{
			PendingTiles.insert({Z, X});
		}
	}
}

void FNavigationSystem::FImpl::FollowColliders(const FScene& Scene)
{
	++NumLooks;
	const FRegistry& Registry = Scene.GetRegistry();
	Registry.ForEach<FColliderComponent>(
		[&](FEntity Entity, const FColliderComponent& Collider)
		{
			if (!Collider.bAffectsNavigation || !IsStaticCollider(Scene, Entity))
			{
				return;
			}
			FColliderState State{
				Scene.GetWorldMatrix(Entity), Collider.Shape, Collider.HalfExtents, Collider.Offset, 0};
			State.MeshId = Collider.MeshId;
			if (const FMeshRendererComponent* MeshRenderer = Registry.FindComponent<FMeshRendererComponent>(Entity);
				MeshRenderer != nullptr && State.MeshId == InvalidMeshId)
			{
				State.MeshId = MeshRenderer->MeshId;
			}
			const auto [Found, bNew] = Obstacles.try_emplace(Entity);
			FObstacleRecord& Record = Found->second;
			Record.SeenIn = NumLooks;
			if (!bNew && Record.State == State)
			{
				return;
			}
			if (!Record.Obstacle.Surface.Corners.empty())
			{
				MarkTiles(Record.Obstacle.Bounds);
			}
			Record.State = State;
			if (!Desc.Surfaces || !Desc.Surfaces(Scene, Entity, Record.Obstacle.Surface) ||
				!std::all_of(Record.Obstacle.Surface.Corners.begin(), Record.Obstacle.Surface.Corners.end(), IsFinite))
			{
				// Physics says why.
				Record.Obstacle.Surface.Corners.clear();
				return;
			}
			Record.Obstacle.Bounds = MakeBounds(Record.Obstacle.Surface.Corners);
			MarkTiles(Record.Obstacle.Bounds);
		});
	std::erase_if(Obstacles,
				  [this](const auto& Entry)
				  {
					  const FObstacleRecord& Record = Entry.second;
					  if (Record.SeenIn == NumLooks)
					  {
						  return false;
					  }
					  if (!Record.Obstacle.Surface.Corners.empty())
					  {
						  MarkTiles(Record.Obstacle.Bounds);
					  }
					  return true;
				  });
}

void FNavigationSystem::FImpl::StartNavMesh()
{
	Query.reset();
	NavMesh.reset();
	Volumes.clear();
	PendingTiles.clear();
	NumTiles = 0;
	++NumBuilds;
	if (Request.Boxes.empty())
	{
		return;
	}
	FBounds All;
	for (size_t Index = 0; Index < Request.Boxes.size(); ++Index)
	{
		FNavVolume& Volume = Volumes.emplace_back();
		Volume.WorldToBox = glm::inverse(Request.Boxes[Index]);
		Volume.HalfSize = Request.Sizes[Index] * 0.5f;
		Volume.Bounds = FBounds{-Volume.HalfSize, Volume.HalfSize}.TransformedBy(Request.Boxes[Index]);
		All.Min = Index == 0 ? Volume.Bounds.Min : glm::min(All.Min, Volume.Bounds.Min);
		All.Max = Index == 0 ? Volume.Bounds.Max : glm::max(All.Max, Volume.Bounds.Max);
	}
	// How many tiles there are is asked before they are counted in whole numbers, which may be too small for it.
	const float TileSize = FNavMeshGrid(Request.Agent, FBounds{}).GetTileSize();
	const glm::vec3 Across = All.GetExtent() / TileSize + 2.0f;
	if (static_cast<double>(Across.x) * static_cast<double>(Across.z) > static_cast<double>(MaxTiles))
	{
		WarnOnce("The scene's NavMeshBounds are too large for characters of a radius of " +
				 std::to_string(Request.Agent.Radius) + " m: there is no nav mesh");
		return;
	}
	Grid = FNavMeshGrid(Request.Agent, All);
	dtNavMeshParams Params{};
	Params.orig[0] = Grid.Origin.x;
	Params.orig[2] = Grid.Origin.y;
	Params.tileWidth = Grid.GetTileSize();
	Params.tileHeight = Grid.GetTileSize();
	Params.maxTiles = Grid.NumTiles.x * Grid.NumTiles.y;
	Params.maxPolys = 1 << 15;
	NavMesh.reset(dtAllocNavMesh());
	Query.reset(dtAllocNavMeshQuery());
	if (!NavMesh || !Query || dtStatusFailed(NavMesh->init(&Params)) ||
		dtStatusFailed(Query->init(NavMesh.get(), MaxSearchNodes)))
	{
		PP_LOG(Navigation, Error, "Cannot make a nav mesh of %d tiles: out of memory", Params.maxTiles);
		Query.reset();
		NavMesh.reset();
	}
}

std::vector<const FNavObstacle*> FNavigationSystem::FImpl::GetObstacles() const
{
	std::vector<std::pair<uint32, const FNavObstacle*>> Sorted;
	Sorted.reserve(Obstacles.size());
	for (const auto& [Entity, Record] : Obstacles)
	{
		Sorted.push_back({Entity.Index, &Record.Obstacle});
	}
	// In the order of the scene, for the same nav mesh every time.
	std::sort(Sorted.begin(), Sorted.end());
	std::vector<const FNavObstacle*> Result;
	Result.reserve(Sorted.size());
	for (const auto& [Index, Obstacle] : Sorted)
	{
		Result.push_back(Obstacle);
	}
	return Result;
}

void FNavigationSystem::FImpl::ReplaceTile(const glm::ivec2& Tile, const FNavTileData& Data)
{
	if (const dtTileRef Old = NavMesh->getTileRefAt(Tile.x, Tile.y, 0); Old != 0)
	{
		NavMesh->removeTile(Old, nullptr, nullptr);
		--NumTiles;
	}
	if (Data.Data == nullptr)
	{
		return;
	}
	if (dtStatusFailed(NavMesh->addTile(Data.Data, Data.Size, DT_TILE_FREE_DATA, 0, nullptr)))
	{
		dtFree(Data.Data);
		return;
	}
	++NumTiles;
}

void FNavigationSystem::FImpl::BuildAllTiles()
{
	const auto Start = std::chrono::steady_clock::now();
	const std::vector<std::pair<int32, int32>> Tiles(PendingTiles.begin(), PendingTiles.end());
	PendingTiles.clear();
	const std::vector<const FNavObstacle*> All = GetObstacles();
	std::vector<FNavTileData> Results(Tiles.size());
	std::atomic<size_t> Next{0};
	const auto Work = [&]
	{
		for (size_t Index = Next++; Index < Tiles.size(); Index = Next++)
		{
			const glm::ivec2 Tile(Tiles[Index].second, Tiles[Index].first);
			Results[Index] = BuildNavMeshTile(Grid, Request.Agent, Tile, All, Volumes);
		}
	};
	std::vector<std::thread> Workers;
	const size_t NumWorkers = std::min<size_t>(Desc.NumWorkerThreads, Tiles.empty() ? 0 : Tiles.size() - 1);
	for (size_t Index = 0; Index < NumWorkers; ++Index)
	{
		Workers.emplace_back(Work);
	}
	Work();
	for (std::thread& Worker : Workers)
	{
		Worker.join();
	}
	for (size_t Index = 0; Index < Tiles.size(); ++Index)
	{
		ReplaceTile(glm::ivec2(Tiles[Index].second, Tiles[Index].first), Results[Index]);
	}
	const std::chrono::duration<double, std::milli> Taken = std::chrono::steady_clock::now() - Start;
	PP_LOG(Navigation,
		   Log,
		   "Made a nav mesh of %u tiles from %zu colliders in %.0f ms",
		   NumTiles,
		   All.size(),
		   Taken.count());
	if (NumTiles == 0)
	{
		WarnOnce("The scene's NavMeshBounds have no ground in them that characters could walk on: it takes solid "
				 "colliders that do not move");
	}
}

void FNavigationSystem::FImpl::BuildPendingTiles()
{
	if (PendingTiles.empty())
	{
		return;
	}
	const std::vector<const FNavObstacle*> All = GetObstacles();
	for (uint32 Count = 0; Count < std::max(Desc.MaxTilesPerUpdate, 1u) && !PendingTiles.empty(); ++Count)
	{
		const auto [Z, X] = *PendingTiles.begin();
		PendingTiles.erase(PendingTiles.begin());
		const glm::ivec2 Tile(X, Z);
		ReplaceTile(Tile, BuildNavMeshTile(Grid, Request.Agent, Tile, All, Volumes));
	}
	++NumBuilds;
}

bool FNavigationSystem::FImpl::FindPlace(const glm::vec3& Point, const glm::vec3& Extent, FNavPlace& Out) const
{
	if (!Query || !IsFinite(Point) || !IsFinite(Extent))
	{
		return false;
	}
	const glm::vec3 Half = glm::abs(Extent);
	FNearestPlaceSearch Search(*Query, Point, Half);
	Query->queryPolygons(&Point.x, &Half.x, &Filter, &Search);
	Out = Search.GetNearest();
	return Out.Polygon != 0;
}

FNavigationSystem::FNavigationSystem(FNavigationDesc InDesc) : Impl(std::make_unique<FImpl>(std::move(InDesc))) {}

FNavigationSystem::~FNavigationSystem() = default;

bool FNavigationSystem::HasNavMesh() const
{
	return Impl->NumTiles > 0;
}

const FNavAgent& FNavigationSystem::GetAgent() const
{
	return Impl->Request.Agent;
}

uint64 FNavigationSystem::GetBuildCount() const
{
	return Impl->NumBuilds;
}

uint32 FNavigationSystem::GetNumPendingTiles() const
{
	return static_cast<uint32>(Impl->PendingTiles.size());
}

void FNavigationSystem::Update(const FScene& Scene, double DeltaSeconds)
{
	FImpl& I = *Impl;
	I.SecondsUntilLook -= DeltaSeconds;
	if (I.SecondsUntilLook <= 0.0)
	{
		I.SecondsUntilLook = I.Desc.CheckInterval;
		FNavMeshRequest Request = I.ReadRequest(Scene);
		const bool bNewRequest = Request != I.Request;
		if (bNewRequest)
		{
			I.Request = std::move(Request);
			I.Obstacles.clear();
			I.StartNavMesh();
		}
		if (I.NavMesh)
		{
			I.FollowColliders(Scene);
		}
		if (I.NavMesh && bNewRequest)
		{
			I.BuildAllTiles();
			return;
		}
	}
	I.BuildPendingTiles();
}

void FNavigationSystem::UpdateNow(const FScene& Scene)
{
	Impl->SecondsUntilLook = 0.0;
	Update(Scene, 0.0);
	while (!Impl->PendingTiles.empty())
	{
		Impl->BuildPendingTiles();
	}
}

bool FNavigationSystem::FindPath(const glm::vec3& Start, const glm::vec3& End, FNavigationPath& OutPath) const
{
	OutPath.Points.clear();
	OutPath.bPartial = false;
	FNavPlace From;
	FNavPlace To;
	if (!Impl->FindPlace(Start, DefaultNavigationExtent, From) || !Impl->FindPlace(End, DefaultNavigationExtent, To))
	{
		return false;
	}
	const dtNavMeshQuery& Query = *Impl->Query;
	std::vector<dtPolyRef>& Polygons = Impl->FoundPolygons;
	int NumPolygons = 0;
	if (dtStatusFailed(Query.findPath(From.Polygon,
									  To.Polygon,
									  &From.Location.x,
									  &To.Location.x,
									  &Impl->Filter,
									  Polygons.data(),
									  &NumPolygons,
									  MaxSearchNodes)) ||
		NumPolygons == 0)
	{
		return false;
	}
	const dtPolyRef Last = Polygons[static_cast<size_t>(NumPolygons) - 1];
	if (Last != To.Polygon)
	{
		OutPath.bPartial = true;
		glm::vec3 Closest = To.Location;
		Query.closestPointOnPoly(Last, &To.Location.x, &Closest.x, nullptr);
		To.Location = Closest;
	}
	// A corner at each polygon is the most there can be.
	std::vector<glm::vec3> Corners(static_cast<size_t>(NumPolygons) + 2);
	int NumCorners = 0;
	if (dtStatusFailed(Query.findStraightPath(&From.Location.x,
											  &To.Location.x,
											  Polygons.data(),
											  NumPolygons,
											  &Corners.front().x,
											  nullptr,
											  nullptr,
											  &NumCorners,
											  static_cast<int>(Corners.size()))) ||
		NumCorners == 0)
	{
		return false;
	}
	Corners.resize(static_cast<size_t>(NumCorners));
	OutPath.Points = std::move(Corners);
	return true;
}

bool FNavigationSystem::ProjectPointToNavigation(const glm::vec3& Point,
												 glm::vec3& OutLocation,
												 const glm::vec3& Extent) const
{
	FNavPlace Place;
	if (!Impl->FindPlace(Point, Extent, Place))
	{
		return false;
	}
	OutLocation = Place.Location;
	return true;
}

bool FNavigationSystem::NavigationRaycast(const glm::vec3& Start, const glm::vec3& End, glm::vec3& OutHitLocation) const
{
	OutHitLocation = Start;
	FNavPlace From;
	if (!IsFinite(End) || !Impl->FindPlace(Start, DefaultNavigationExtent, From))
	{
		return true;
	}
	const dtNavMeshQuery& Query = *Impl->Query;
	std::vector<dtPolyRef>& Polygons = Impl->FoundPolygons;
	dtRaycastHit Hit{};
	Hit.path = Polygons.data();
	Hit.maxPath = MaxSearchNodes;
	if (dtStatusFailed(Query.raycast(From.Polygon, &From.Location.x, &End.x, &Impl->Filter, 0, &Hit, 0)))
	{
		return true;
	}
	const bool bBlocked = Hit.t <= 1.0f;
	OutHitLocation = bBlocked ? From.Location + (End - From.Location) * Hit.t : End;
	// On the ground, which may go up and down on the way.
	if (Hit.pathCount > 0)
	{
		float Height = 0.0f;
		if (dtStatusSucceed(
				Query.getPolyHeight(Polygons[static_cast<size_t>(Hit.pathCount) - 1], &OutHitLocation.x, &Height)))
		{
			OutHitLocation.y = Height;
		}
	}
	return bBlocked;
}

bool FNavigationSystem::GetRandomPoint(glm::vec3& OutLocation)
{
	if (!HasNavMesh())
	{
		return false;
	}
	// Detour asks a plain function for its random numbers.
	thread_local FImpl* Source = nullptr;
	Source = Impl.get();
	const auto GetNumber = [] { return Source->GetRandomNumber(); };
	FNavPlace Place;
	const bool bFound =
		dtStatusSucceed(Impl->Query->findRandomPoint(&Impl->Filter, GetNumber, &Place.Polygon, &Place.Location.x)) &&
		Place.Polygon != 0;
	Source = nullptr;
	if (bFound)
	{
		OutLocation = Place.Location;
	}
	return bFound;
}

bool FNavigationSystem::GetRandomReachablePointInRadius(const glm::vec3& Origin, float Radius, glm::vec3& OutLocation)
{
	FNavPlace Center;
	if (!std::isfinite(Radius) || Radius < 0.0f || !Impl->FindPlace(Origin, DefaultNavigationExtent, Center))
	{
		return false;
	}
	OutLocation = Center.Location;
	if (Radius == 0.0f)
	{
		return true;
	}
	// The ground around it, as far as one can walk without leaving the circle.
	const dtNavMeshQuery& Query = *Impl->Query;
	std::vector<dtPolyRef>& Polygons = Impl->FoundPolygons;
	int NumPolygons = 0;
	if (dtStatusFailed(Query.findPolysAroundCircle(Center.Polygon,
												   &Center.Location.x,
												   Radius,
												   &Impl->Filter,
												   Polygons.data(),
												   nullptr,
												   nullptr,
												   &NumPolygons,
												   MaxSearchNodes)))
	{
		return false;
	}
	// Points anywhere in the circle, until one is on that ground. Most are, unless there is next to none.
	constexpr int32 MaxTries = 64;
	for (int32 Try = 0; Try < MaxTries; ++Try)
	{
		const float Angle = Impl->GetRandomNumber() * 2.0f * glm::pi<float>();
		const float Distance = std::sqrt(Impl->GetRandomNumber()) * Radius;
		const glm::vec3 Point =
			Center.Location + glm::vec3(std::cos(Angle) * Distance, 0.0f, std::sin(Angle) * Distance);
		std::vector<glm::vec3> Floors;
		for (int32 Index = 0; Index < NumPolygons; ++Index)
		{
			const dtPolyRef Polygon = Polygons[static_cast<size_t>(Index)];
			glm::vec3 OnGround(0.0f);
			bool bAbove = false;
			if (dtStatusSucceed(Query.closestPointOnPoly(Polygon, &Point.x, &OnGround.x, &bAbove)) && bAbove)
			{
				Floors.push_back(OnGround);
			}
		}
		if (!Floors.empty())
		{
			const size_t Floor = static_cast<size_t>(Impl->GetRandomNumber() * static_cast<float>(Floors.size()));
			OutLocation = Floors[std::min(Floor, Floors.size() - 1)];
			return true;
		}
	}
	return true;
}

std::vector<glm::vec3> FNavigationSystem::GetSurface() const
{
	std::vector<glm::vec3> Corners;
	const dtNavMesh* const NavMesh = Impl->NavMesh.get();
	for (int32 TileIndex = 0; NavMesh != nullptr && TileIndex < NavMesh->getMaxTiles(); ++TileIndex)
	{
		const dtMeshTile* const Tile = NavMesh->getTile(TileIndex);
		for (int32 Index = 0; Tile->header != nullptr && Index < Tile->header->polyCount; ++Index)
		{
			const dtPoly& Polygon = Tile->polys[Index];
			const dtPolyDetail& Detail = Tile->detailMeshes[Index];
			for (uint32 Triangle = 0; Triangle < Detail.triCount; ++Triangle)
			{
				const unsigned char* const Used = &Tile->detailTris[(Detail.triBase + Triangle) * 4];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					// The polygon's own corners come first, then those that give it its height.
					const float* const Position =
						Used[Corner] < Polygon.vertCount
							? &Tile->verts[Polygon.verts[Used[Corner]] * 3]
							: &Tile->detailVerts[(Detail.vertBase + Used[Corner] - Polygon.vertCount) * 3];
					Corners.push_back(glm::vec3(Position[0], Position[1], Position[2]));
				}
			}
		}
	}
	return Corners;
}
