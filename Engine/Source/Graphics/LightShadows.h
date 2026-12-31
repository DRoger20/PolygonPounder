#pragma once

#include "Graphics/LocalLights.h"
#include "Graphics/ShadowCascades.h"

#include <glm/glm.hpp>

#include <span>
#include <vector>

/** What a light sees in one direction, and its square in the shadow atlas: a spot light has one, a point light six. */
struct FShadowFace
{
	/** To the right in its image, up, and backwards from where it looks. */
	glm::mat3 Axes{1.0f};
	/** The tangent of half the angle that it sees. */
	float TanHalfAngle = 1.0f;
	/** Metres from the light along the way it looks to where the depths of its image are 0 and 1. */
	float Near = 0.0f;
	float Far = 1.0f;
	/** From the world to the clip space of its image. */
	glm::mat4 ViewProjection{1.0f};
	/** The upper left corner of its square in the atlas, and the width of that, in pixels. */
	glm::uvec2 Corner{0};
	/** 0 if the camera sees nothing that it could cast a shadow on. */
	uint32 Size = 0;
	/** The meshes to draw into it, as indices in those given to FindShadowCasters, in their order. */
	std::vector<uint32> Casters;

	/** The part of the shadow atlas that its image takes up more than it needs, for filters at its edges, in pixels. */
	static constexpr uint32 Margin = 2;
};

/** The shadows of point and spot lights in one image. They share one large depth texture, the atlas. */
struct FLightShadows
{
	static constexpr uint32 NoFaces = 0xFFFFFFFFu;

	std::vector<FShadowFace> Faces;
	/** For each light, the first of its faces, or NoFaces if it casts no shadows. */
	std::vector<uint32> FirstFaces;
	/** The lights that should cast shadows, but the atlas has no room for them. */
	uint32 NumWithoutRoom = 0;
};

/** The faces of a light that casts shadows. */
inline uint32 GetNumShadowFaces(const FLocalLight& Light)
{
	return Light.bSpot ? 1 : 6;
}

/**
 * Finds room for the shadows of lights in an atlas of AtlasSize x AtlasSize pixels, a power of two. A light gets the
 * more of it the larger it is in the image. Where that is more than there is, the largest squares are halved until
 * there is room for all, and when there is none for that either, the lights that are smallest in the image go without.
 */
FLightShadows
FitLightShadows(const FCameraView& View, float AspectRatio, std::span<const FLocalLight> Lights, uint32 AtlasSize);

/** Finds which meshes are to be drawn into the faces of the lights that Shadows was made for. */
void FindShadowCasters(std::span<const FLocalLight> Lights,
					   std::span<const FShadowMesh> Meshes,
					   FLightShadows& Shadows);
