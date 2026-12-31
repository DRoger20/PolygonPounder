#pragma once

#include "Core/ImageData.h"
#include "Core/Scene.h"
#include "Core/WidgetLayout.h"

#include <glm/glm.hpp>

#include <array>
#include <optional>
#include <vector>

/** The icons that stand for lights in the editor's viewport, where nothing else shows where they are. */
enum class ELightIcon : uint8
{
	Point,
	Spot,
	Directional,
};

inline constexpr size_t NumLightIcons = 3;

/** An icon's image: white with a dark edge, to be tinted, on a transparent ground. */
FImageData MakeLightIcon(ELightIcon Icon);

/** An icon for each entity of the scene with a light, in the light's colour. Textures are those of ELightIcon. */
std::vector<FViewIcon> GetLightIcons(const FScene& Scene, const std::array<FTextureId, NumLightIcons>& Textures);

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
 * arrow the way a directional light shines. Nothing for entities without a light, or whose light gives none.
 */
std::vector<FWorldLine> GetLightShape(const FScene& Scene, FEntity Entity);

/** The part of a line in front of the camera as pixels of an image of ScreenSize, if there is one. */
std::optional<std::array<glm::vec2, 2>>
ProjectLine(const FWorldLine& Line, const glm::mat4& ViewProjection, const glm::vec2& ScreenSize);
