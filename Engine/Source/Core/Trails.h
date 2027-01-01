#pragma once

#include "Core/Components.h"
#include "Core/MeshData.h"
#include "Core/Scene.h"

#include <glm/glm.hpp>

#include <vector>

/**
 * Lets a trail follow its entity, whose matrix is World, for DeltaSeconds: what is older than its Lifetime goes, and
 * the way that the entity has come since the last time is added. With 0 seconds nothing changes.
 */
void UpdateTrail(FTrailComponent& Trail, const glm::mat4& World, float DeltaSeconds);

/** The same for all trails of a scene. */
void UpdateTrails(FScene& Scene, float DeltaSeconds);

/** Takes all trails away; they begin anew with the next update. */
void ResetTrails(FScene& Scene);

/** A place along a ribbon, as it is drawn. */
struct FRibbonPoint
{
	/** Its middle, in the world. */
	glm::vec3 Position{0.0f};
	/** Across, in metres. */
	float Width = 0.0f;
	/** Linear, times the texture's. */
	glm::vec4 Color{1.0f};
	/** The direction of its width, of length 1. 0 for a ribbon that turns to face the camera. */
	glm::vec3 Side{0.0f};
	/** Where it is along the texture: 0 is its top and 1 its bottom. */
	float Along = 0.0f;
	/** A ribbon begins here, rather than that it goes on from the point before. */
	bool bBegins = false;
};

/** Adds what a trail looks like now to OutPoints, from its newest end to the oldest. */
void AddTrailRibbon(const FTrailComponent& Trail, std::vector<FRibbonPoint>& OutPoints);

/** The box that points from First on are in as they are drawn. Zero without any. */
FBounds GetRibbonBounds(const std::vector<FRibbonPoint>& Points, size_t First = 0);
