#pragma once

#include "../Physics/PhysicsFixture.h"

#include "Core/Scene.h"
#include "Navigation/NavigationSystem.h"
#include "Physics/ColliderSurfaces.h"

#include <doctest/doctest.h>

#include <memory>
#include <utility>

/** A scene with solid ground, 40 m on each side with its top at y = 0, in a box where characters find their way. */
struct FNavigationFixture
{
	FScene Scene;
	std::unique_ptr<FNavigationSystem> Navigation;
	FEntity Ground;
	FEntity Bounds;

	explicit FNavigationFixture(FMeshGeometrySource Meshes = {}, uint32 NumWorkerThreads = 0)
	{
		FNavigationDesc Desc;
		Desc.Surfaces = MakeColliderSurfaceSource(std::move(Meshes));
		Desc.NumWorkerThreads = NumWorkerThreads;
		Navigation = std::make_unique<FNavigationSystem>(std::move(Desc));
		Ground = AddBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f));
		Bounds = Scene.CreateEntity("Bounds");
		Scene.GetRegistry().AddComponent<FNavMeshBoundsComponent>(Bounds).Size = glm::vec3(40.0f, 20.0f, 40.0f);
	}

	/** A solid box of this size around a point. */
	FEntity AddBox(const glm::vec3& Center, const glm::vec3& Size)
	{
		const FEntity Entity = Scene.CreateEntity("Box");
		Transform(Entity).Position = Center;
		Scene.GetRegistry().AddComponent<FColliderComponent>(Entity).HalfExtents = Size * 0.5f;
		return Entity;
	}

	FTransformComponent& Transform(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}
	FColliderComponent& Collider(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FColliderComponent>(Entity);
	}
	FNavMeshBoundsComponent& GetBounds() { return Scene.GetRegistry().GetComponent<FNavMeshBoundsComponent>(Bounds); }

	/** Updates until the nav mesh is that of the scene as it is now. */
	void Build()
	{
		Navigation->Update(Scene, 1.0);
		for (int32 Update = 0; Update < 100 && Navigation->GetNumPendingTiles() > 0; ++Update)
		{
			Navigation->Update(Scene, 0.0);
		}
		REQUIRE(Navigation->GetNumPendingTiles() == 0);
	}

	FNavigationPath FindPath(const glm::vec3& Start, const glm::vec3& End) const
	{
		FNavigationPath Path;
		REQUIRE(Navigation->FindPath(Start, End, Path));
		REQUIRE_FALSE(Path.Points.empty());
		return Path;
	}

	/** Whether one can stand here: the nav mesh is at this place, and not just near it. */
	bool IsWalkable(const glm::vec3& Point) const
	{
		glm::vec3 Found;
		return Navigation->ProjectPointToNavigation(Point, Found, glm::vec3(0.05f, 0.2f, 0.05f));
	}
};

inline bool IsNear(const glm::vec3& A, const glm::vec3& B, float Distance)
{
	return glm::distance(A, B) <= Distance;
}
