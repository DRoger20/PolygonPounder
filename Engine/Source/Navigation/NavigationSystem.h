#pragma once

#include "Core/LandscapeLibrary.h"
#include "Core/NavigationTypes.h"
#include "Core/PhysicsTypes.h"
#include "Core/System.h"

#include <memory>
#include <utility>
#include <vector>

struct FNavigationDesc
{
	/** Where the shapes of colliders come from (MakeColliderSurfaceSource). Without it, there is no nav mesh. */
	FColliderSurfaceSource Surfaces;
	/** Where the ground of landscapes comes from, for the colliders that have it (GetColliderLandscape). */
	FLandscapeSource Landscapes;
	/**
	 * Threads that make a whole nav mesh, together with the calling one, which waits for them; it is the same with any
	 * number of them. Changes later on are made by the calling thread alone.
	 */
	uint32 NumWorkerThreads = 0;
	/** Seconds between two looks at whether the scene's colliders changed. */
	double CheckInterval = 0.2;
	/** The tiles that are made again in one update, at most. */
	uint32 MaxTilesPerUpdate = 4;
	/** What random points start from: the same seed gives the same ones. */
	uint32 RandomSeed = 1;
};

/**
 * Makes the nav mesh of a scene from its colliders (Recast), and finds ways over it (Detour). To be used by one thread.
 */
class FNavigationSystem final : public INavigationSystem
{
public:
	explicit FNavigationSystem(FNavigationDesc InDesc);
	~FNavigationSystem() override;

	FNavigationSystem(const FNavigationSystem&) = delete;
	FNavigationSystem& operator=(const FNavigationSystem&) = delete;

	bool HasNavMesh() const override;
	const FNavAgent& GetAgent() const override;
	uint64 GetBuildCount() const override;
	bool FindPath(const glm::vec3& Start, const glm::vec3& End, FNavigationPath& OutPath) const override;
	bool ProjectPointToNavigation(const glm::vec3& Point,
								  glm::vec3& OutLocation,
								  const glm::vec3& Extent = DefaultNavigationExtent) const override;
	bool NavigationRaycast(const glm::vec3& Start, const glm::vec3& End, glm::vec3& OutHitLocation) const override;
	bool GetRandomPoint(glm::vec3& OutLocation) override;
	bool GetRandomReachablePointInRadius(const glm::vec3& Origin, float Radius, glm::vec3& OutLocation) override;
	std::vector<glm::vec3> GetSurface() const override;
	void Update(const FScene& Scene, double DeltaSeconds) override;
	void UpdateNow(const FScene& Scene) override;

	/** The tiles that still have to be made again because of changes in the scene. */
	uint32 GetNumPendingTiles() const;

private:
	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};

/**
 * Keeps the nav mesh of the scene that plays up to date, at the start of each frame. Add it before the systems of the
 * game's code, which finds the nav mesh made when it begins to play.
 */
class FNavigationUpdateSystem final : public FSystem
{
public:
	explicit FNavigationUpdateSystem(std::unique_ptr<INavigationSystem> InNavigation)
		: Navigation(std::move(InNavigation))
	{
	}

	void OnBeginFrame(FScene& Scene) override
	{
		Navigation->Update(Scene, LastFrameSeconds);
		LastFrameSeconds = 0.0;
	}
	void OnUpdate(FScene& Scene, double DeltaSeconds) override
	{
		(void)Scene;
		LastFrameSeconds = DeltaSeconds;
	}

	INavigationSystem& GetNavigation() { return *Navigation; }

private:
	std::unique_ptr<INavigationSystem> Navigation;
	double LastFrameSeconds = 0.0;
};
