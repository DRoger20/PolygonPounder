#pragma once

#include "Core/ImageData.h"
#include "Core/Scene.h"
#include "Core/WidgetLayout.h"

#include <glm/glm.hpp>

#include <array>
#include <optional>
#include <vector>

/** The icons that stand for entities in the editor's viewport where nothing else shows where they are. */
enum class EEntityIcon : uint8
{
	PointLight,
	SpotLight,
	DirectionalLight,
	ParticleSystem,
	Fog,
	LevelStreaming,
};

inline constexpr size_t NumEntityIcons = 6;

/** An icon's image: white with a dark edge, to be tinted, on a transparent ground. */
FImageData MakeEntityIcon(EEntityIcon Icon);

/**
 * An icon for each entity of the scene with a light, a particle system, fog or a scene to be streamed, in the colour of
 * that. Textures are those of EEntityIcon.
 */
std::vector<FViewIcon> GetEntityIcons(const FScene& Scene, const std::array<FTextureId, NumEntityIcons>& Textures);

/** A line in the world that shows something about the selected entity. */
struct FWorldLine
{
	glm::vec3 From{0.0f};
	glm::vec3 To{0.0f};
	/** Less important than the others. */
	bool bFaint = false;
};

/**
 * What an entity's light shines on: a ball around a point light, a spot light's outer and (faint) inner cone, and an
 * arrow the way a directional light shines. For a particle system, the shape that particles come from, with a cone as
 * long as they go in a second at most. The boxes of reverb zones and nav mesh bounds, and how near the camera has to
 * come to a scene that is streamed. Nothing for other entities, or
 * for a light that gives none.
 */
std::vector<FWorldLine> GetEntityShape(const FScene& Scene, FEntity Entity);

/** The part of a line in front of the camera as pixels of an image of ScreenSize, if there is one. */
std::optional<std::array<glm::vec2, 2>>
ProjectLine(const FWorldLine& Line, const glm::mat4& ViewProjection, const glm::vec2& ScreenSize);
