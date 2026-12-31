#pragma once

#include "Core/Components.h"
#include "Core/Scene.h"

#include <glm/glm.hpp>

#include <span>
#include <vector>

/** Where a widget (FWidgetComponent) is on the screen, in pixels from the top left. */
struct FWidgetRect
{
	FEntity Entity;
	glm::vec2 Min{0.0f};
	glm::vec2 Size{0.0f};
	/**
	 * How deep in the view it is, as depth buffers hold it: surfaces nearer than that hide it. 0, as near as can be,
	 * for widgets that nothing hides.
	 */
	float Depth = 0.0f;

	bool Contains(const glm::vec2& Point) const
	{
		return Point.x >= Min.x && Point.y >= Min.y && Point.x < Min.x + Size.x && Point.y < Min.y + Size.y;
	}
};

/** Pixels to a widget unit on a screen of this size: its shortest side / 1080, as Unreal's default DPI scaling. */
float GetWidgetScale(const glm::vec2& ScreenSize);

/**
 * Whether the scene has widgets on the screen rather than in the world (EWidgetSpace), visible or not: it then has
 * something to show without a camera.
 */
bool HasScreenWidgets(const FScene& Scene);

/**
 * Lays out the scene's widgets on a screen of ScreenSize pixels, in the order they are drawn: first those in the world,
 * the farthest first, then those on the screen in the order of scene files and the editor's Outliner, and each before
 * the widgets below it. Hidden widgets, and the widgets below them, are left out.
 *
 * View is what the screen shows, for the widgets in the world; null is what the scene's camera sees
 * (FScene::GetCameraView). Those in front of and behind what it sees, and all of them without a camera, are left out.
 */
std::vector<FWidgetRect>
LayoutWidgets(const FScene& Scene, const glm::vec2& ScreenSize, const FCameraView* View = nullptr);

/**
 * An image that a tool shows at a place in the world, facing the camera, for something that cannot be seen itself: a
 * light in the editor. It is no part of the scene.
 */
struct FViewIcon
{
	/** What it stands for, which a click on it means. */
	FEntity Entity;
	/** Its middle. */
	glm::vec3 Position{0.0f};
	FTextureId TextureId = InvalidTextureId;
	/** Multiplies the image; authored for display. */
	glm::vec4 Color{1.0f};
};

/** An icon on the screen. */
struct FViewIconRect
{
	FWidgetRect Rect;
	/** One of those that were laid out. */
	const FViewIcon* Icon = nullptr;
};

/**
 * Lays out icons on a screen of ScreenSize pixels, the farthest first. They look half a metre large, but never larger
 * than 40 pixels, and those that would have less than 8 are left out, as are those outside of the view.
 */
std::vector<FViewIconRect>
LayoutIcons(std::span<const FViewIcon> Icons, const glm::vec2& ScreenSize, const FCameraView& View);

/** The filled part of a progress bar, in pixels, and the part of its texture that shows there: 0 to 1. */
struct FProgressBarFill
{
	glm::vec2 Min{0.0f};
	glm::vec2 Size{0.0f};
	glm::vec2 MinUV{0.0f};
	glm::vec2 MaxUV{1.0f};
};

/** What is filled of the bar of a widget that is at Rect, on a screen with Scale pixels to a widget unit. */
FProgressBarFill GetProgressBarFill(const FProgressBarComponent& Bar, const FWidgetRect& Rect, float Scale);

/**
 * The widget drawn last at a point, or NullEntity. Only buttons and widgets that show something count: an Image, a
 * progress bar (its empty part too) or a text whose colour is not fully transparent.
 */
FEntity FindWidgetAt(const FScene& Scene, std::span<const FWidgetRect> Layout, const glm::vec2& Point);
