#pragma once

#include "Core/Components.h"
#include "Core/MeshData.h"

#include <glm/glm.hpp>

#include <span>
#include <vector>

/** The most shadow maps a directional light has. */
inline constexpr uint32 MaxShadowCascades = 4;

/** A mesh, as far as shadows are concerned. */
struct FShadowMesh
{
	/** Around it, in its own space. */
	FBounds Bounds;
	glm::mat4 World{1.0f};
	bool bCastsShadow = true;
	/** It is in the image, and shadows fall on it. */
	bool bShowsShadow = true;
};

/** A square of the world, seen along the light, that one shadow map is for. Lengths are in metres, in light space. */
struct FShadowCascade
{
	glm::vec2 Center{0.0f};
	/** The map's width. */
	float Width = 1.0f;
	/** The depth along the light at which the map's depth is 0, and how far it is from there to where it is 1. */
	float NearDepth = 0.0f;
	float DepthRange = 1.0f;
	/** What has to be drawn into the map, as indices in the meshes it was made for, in their order. */
	std::vector<uint32> Casters;
};

/** The shadow maps of a directional light for one image. */
struct FShadowCascades
{
	/** From the world to light space: x and y are across the light, and z grows the way it shines. A rotation, in
	 * metres. */
	glm::mat4 WorldToLight{1.0f};
	/** From near the camera to far away. Each covers more than the one before, less finely. Empty without shadows. */
	std::vector<FShadowCascade> Cascades;
	/** The last cascade covers all meshes, so there are shadows at any distance from the camera. */
	bool bCoversAll = false;
	/** Otherwise, how far in front of the camera they end. */
	float Distance = 0.0f;

	/** From the world to the clip space of a cascade's shadow map. */
	glm::mat4 GetViewProjection(const FShadowCascade& Cascade) const;
};

/**
 * Fits shadow maps of MapSize x MapSize pixels to what a camera sees. The way in front of it up to Distance is cut into
 * MaxShadowCascades pieces, short ones near the camera and long ones far away, and each gets a map, so that shadows
 * are sharp where they can be seen well. A piece without anything to see in it has none, and once all meshes together
 * fit into the square of a piece, one map around them takes its place and that of all pieces behind it.
 *
 * While the camera moves and turns, the squares keep their size and move by whole pixels of their maps, or the edges of
 * shadows would crawl.
 */
FShadowCascades FitShadowCascades(const FCameraView& View,
								  float AspectRatio,
								  const glm::vec3& LightDirection,
								  float Distance,
								  uint32 MapSize,
								  std::span<const FShadowMesh> Meshes);
