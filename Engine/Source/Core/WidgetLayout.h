#pragma once

#include "Core/Scene.h"

#include <glm/vec2.hpp>

#include <span>
#include <vector>

struct FProgressBarComponent;

/** Where a widget (FWidgetComponent) is on the screen, in pixels from the top left. */
struct FWidgetRect
{
	FEntity Entity;
	glm::vec2 Min{0.0f};
	glm::vec2 Size{0.0f};

	bool Contains(const glm::vec2& Point) const
	{
		return Point.x >= Min.x && Point.y >= Min.y && Point.x < Min.x + Size.x && Point.y < Min.y + Size.y;
	}
};

/** Pixels to a widget unit on a screen of this size: its shortest side / 1080, as Unreal's default DPI scaling. */
float GetWidgetScale(const glm::vec2& ScreenSize);

/** Whether the scene has a user interface, visible or not: it then has something to show without a camera. */
bool HasWidgets(const FScene& Scene);

/**
 * Lays out the scene's widgets on a screen of ScreenSize pixels, in the order they are drawn: that of scene files and
 * the editor's Outliner, each before the widgets below it. Hidden widgets, and the widgets below them, are left out.
 */
std::vector<FWidgetRect> LayoutWidgets(const FScene& Scene, const glm::vec2& ScreenSize);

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
