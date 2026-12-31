#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>

#include <vector>

class FScene;

/** Whom a nav mesh is for (FNavMeshBoundsComponent), in metres and degrees. */
struct FNavAgent
{
	float Radius = 0.35f;
	float Height = 1.8f;
	float MaxSlope = 50.0f;
	float StepHeight = 0.3f;

	bool operator==(const FNavAgent&) const = default;
};

/** A way through a scene. */
struct FNavigationPath
{
	/** Where to go, one after the other in straight lines over the ground: the start first, and the goal last. */
	std::vector<glm::vec3> Points;
	/** There is no way to the goal: this one ends where it gets closest to it. */
	bool bPartial = false;

	/** Metres from the first point to the last. */
	float GetLength() const;
};

/** How far from a point the nav mesh is looked for, in metres along each axis: people name places beside it. */
inline constexpr glm::vec3 DefaultNavigationExtent{2.0f, 2.5f, 2.0f};

/**
 * Finds ways through a scene for characters, after Unreal's navigation system: over the nav mesh, the ground where they
 * can stand and walk in the scene's FNavMeshBoundsComponent boxes. FNavigationSystem (the Navigation module) implements
 * it. Code that only needs this interface does not depend on that module, which is optional.
 *
 * Points are given and returned in world space. Those given need not be on the nav mesh: the nearest place on it within
 * DefaultNavigationExtent stands for them.
 */
class INavigationSystem
{
public:
	virtual ~INavigationSystem() = default;

	/** The scene has ground to walk on in a box. */
	virtual bool HasNavMesh() const = 0;

	/** Whom the nav mesh is for. */
	virtual const FNavAgent& GetAgent() const = 0;

	/** Grows each time the nav mesh changes: paths found before may lead through a wall by now. */
	virtual uint64 GetBuildCount() const = 0;

	/**
	 * The shortest way from one point to another, or as close to it as there is one (FNavigationPath::bPartial). False,
	 * with no points, if either is not near the nav mesh.
	 */
	virtual bool FindPath(const glm::vec3& Start, const glm::vec3& End, FNavigationPath& OutPath) const = 0;

	/** The nearest place on the nav mesh to a point, no farther away than Extent along any axis. */
	virtual bool ProjectPointToNavigation(const glm::vec3& Point,
										  glm::vec3& OutLocation,
										  const glm::vec3& Extent = DefaultNavigationExtent) const = 0;

	/**
	 * Walks straight from one point towards another. True if a wall or an edge is in the way, with the place where it
	 * is; else OutHitLocation is where the walk ends.
	 */
	virtual bool NavigationRaycast(const glm::vec3& Start, const glm::vec3& End, glm::vec3& OutHitLocation) const = 0;

	/** Any place on the nav mesh, also one that cannot be reached from the others. */
	virtual bool GetRandomPoint(glm::vec3& OutLocation) = 0;

	/** Any place no farther than Radius metres from Origin, in a horizontal line, that can be walked to from there. */
	virtual bool GetRandomReachablePointInRadius(const glm::vec3& Origin, float Radius, glm::vec3& OutLocation) = 0;

	/** The nav mesh's surface, to be shown: three corners for each triangle, counter-clockwise seen from above. */
	virtual std::vector<glm::vec3> GetSurface() const = 0;

	/**
	 * For whoever runs the scene, every frame: makes the nav mesh when there is none yet or its boxes changed, and
	 * again in the places where colliders have changed, a little at a time.
	 */
	virtual void Update(const FScene& Scene, double DeltaSeconds) = 0;

	/** The same for tools that ask about the scene as it is this moment: looks at once and leaves nothing for later. */
	virtual void UpdateNow(const FScene& Scene) = 0;
};
