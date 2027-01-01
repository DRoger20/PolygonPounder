#pragma once

#include "Core/Components.h"
#include "Core/Entity.h"
#include "Core/Frustum.h"
#include "Core/OcclusionCulling.h"

#include <glm/glm.hpp>

#include <array>
#include <span>
#include <vector>

class FScene;

/** A light with a place in the world, a point or a spot light, as the renderer works with it. */
struct FLocalLight
{
	glm::vec3 Position{0.0f};
	/** To the right, up and backwards, of length 1: a spot light shines along -Z. A point light's are the world's. */
	glm::mat3 Axes{1.0f};
	/** Colour times intensity. */
	glm::vec3 Color{0.0f};
	/** Metres to where nothing of it is left. */
	float Radius = 0.0f;
	float SourceRadius = 0.0f;
	bool bSpot = false;
	/** From the middle of a spot light's cone, in radians. The outer one is the larger. */
	float InnerAngle = 0.0f;
	float OuterAngle = 0.0f;
	bool bCastShadows = false;
	float ShadowBias = 0.0f;
	/** The sphere that all it shines on is in. */
	glm::vec3 BoundsCenter{0.0f};
	float BoundsRadius = 0.0f;
};

/** An entity's point and spot light, if it has them. None that gives no light, or has no usable numbers. */
std::vector<FLocalLight> GetLocalLights(const FScene& Scene, FEntity Entity);

/**
 * The point and spot lights of a scene that shine on something in a view, without those that give no light, and without
 * those that only shine on what is hidden.
 */
std::vector<FLocalLight>
GatherLocalLights(const FScene& Scene, const FFrustum& Frustum, const FOcclusionBuffer& Occlusion = FOcclusionBuffer());

/**
 * Which lights shine where in an image. The view is cut into clusters: a grid across the image and, for each of its
 * cells, slices that get longer with the distance from the camera. A pixel looks at the lights of its cluster only, so
 * what a light costs depends on how much of the image it shines on, and not on how many others there are.
 */
struct FLightClusters
{
	static constexpr uint32 CountX = 16;
	static constexpr uint32 CountY = 9;
	static constexpr uint32 CountZ = 24;
	/** The most entries that Lights has. Lights that have no room any more are left out. */
	static constexpr uint32 MaxEntries = 1u << 20;

	/** The slice of a point Depth metres in front of the camera is log2(Depth) * SliceScale + SliceOffset. */
	float SliceScale = 0.0f;
	float SliceOffset = 0.0f;
	/** For each cluster, where its lights begin in Lights, and how many they are. X first, then Y (from the top). */
	std::vector<glm::uvec2> Clusters;
	/** Lights, as indices in those the clusters were made for. */
	std::vector<uint32> Lights;
	/** False if MaxEntries was not enough. */
	bool bComplete = true;

	/** The cluster of a point of the image, from 0 to 1 from the top left, so many metres in front of the camera. */
	uint32 GetCluster(const glm::vec2& Point, float Depth) const;
};

FLightClusters MakeLightClusters(const FCameraView& View, float AspectRatio, std::span<const FLocalLight> Lights);
