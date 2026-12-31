#pragma once

#include "Core/Components.h"
#include "Core/NavigationTypes.h"
#include "Core/Scene.h"

#include <glm/glm.hpp>

#include <cmath>
#include <optional>
#include <vector>

/**
 * Navigation for editor tests, without the module: the ground is flat and the scene's first NavMeshBounds makes a nav
 * mesh of it, a square of its Size around its place. Paths are straight, and partial if they lead out of the square.
 */
class FFakeNavigation final : public INavigationSystem
{
public:
	bool HasNavMesh() const override { return Center.has_value(); }
	const FNavAgent& GetAgent() const override { return Agent; }
	uint64 GetBuildCount() const override { return NumBuilds; }

	bool FindPath(const glm::vec3& Start, const glm::vec3& End, FNavigationPath& OutPath) const override
	{
		OutPath = FNavigationPath{};
		if (!HasNavMesh())
		{
			return false;
		}
		const glm::vec3 Last = Clamp(End);
		OutPath.Points = {Start, Last};
		OutPath.bPartial = Last != End;
		return true;
	}

	bool ProjectPointToNavigation(const glm::vec3& Point,
								  glm::vec3& OutLocation,
								  const glm::vec3& Extent = DefaultNavigationExtent) const override
	{
		// Any place at its height is near enough for a path to lead towards it.
		OutLocation = Clamp(Point);
		return HasNavMesh() && std::abs(Point.y - Center->y) <= Extent.y;
	}

	bool NavigationRaycast(const glm::vec3& Start, const glm::vec3& End, glm::vec3& OutHitLocation) const override
	{
		(void)Start;
		OutHitLocation = Clamp(End);
		return OutHitLocation != End;
	}

	bool GetRandomPoint(glm::vec3& OutLocation) override
	{
		OutLocation = Center.value_or(glm::vec3(0.0f));
		return HasNavMesh();
	}

	bool GetRandomReachablePointInRadius(const glm::vec3& Origin, float Radius, glm::vec3& OutLocation) override
	{
		(void)Radius;
		OutLocation = Clamp(Origin);
		return HasNavMesh();
	}

	std::vector<glm::vec3> GetSurface() const override
	{
		if (!HasNavMesh())
		{
			return {};
		}
		const glm::vec3 A = *Center + glm::vec3(-HalfSize.x, 0.0f, -HalfSize.y);
		const glm::vec3 B = *Center + glm::vec3(-HalfSize.x, 0.0f, HalfSize.y);
		const glm::vec3 C = *Center + glm::vec3(HalfSize.x, 0.0f, HalfSize.y);
		const glm::vec3 D = *Center + glm::vec3(HalfSize.x, 0.0f, -HalfSize.y);
		return {A, B, C, A, C, D};
	}

	void Update(const FScene& Scene, double DeltaSeconds) override
	{
		(void)DeltaSeconds;
		++NumUpdates;
		std::optional<glm::vec3> NewCenter;
		glm::vec2 NewHalfSize(0.0f);
		Scene.GetRegistry().ForEach<FNavMeshBoundsComponent>(
			[&](FEntity Entity, const FNavMeshBoundsComponent& Bounds)
			{
				if (!NewCenter)
				{
					NewCenter = glm::vec3(Scene.GetWorldMatrix(Entity)[3]);
					NewHalfSize = glm::vec2(Bounds.Size.x, Bounds.Size.z) * 0.5f;
				}
			});
		if (NewCenter != Center || NewHalfSize != HalfSize)
		{
			Center = NewCenter;
			HalfSize = NewHalfSize;
			++NumBuilds;
		}
	}

	void UpdateNow(const FScene& Scene) override { Update(Scene, 0.0); }

	int32 NumUpdates = 0;

private:
	glm::vec3 Clamp(const glm::vec3& Point) const
	{
		const glm::vec3 Middle = Center.value_or(glm::vec3(0.0f));
		return {glm::clamp(Point.x, Middle.x - HalfSize.x, Middle.x + HalfSize.x),
				Middle.y,
				glm::clamp(Point.z, Middle.z - HalfSize.y, Middle.z + HalfSize.y)};
	}

	FNavAgent Agent;
	std::optional<glm::vec3> Center;
	glm::vec2 HalfSize{0.0f};
	uint64 NumBuilds = 0;
};
