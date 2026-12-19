#pragma once

#include "Core/Scene.h"

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

/** What the mouse did to a button (FButtonComponent) in a frame. */
enum class EButtonEvent : uint8
{
	/** The cursor came onto it, or left it. */
	Hovered,
	Unhovered,
	/** The left mouse button went down on it; and then up, wherever the cursor is by then. */
	Pressed,
	Released,
	/** Released with the cursor on it, which is what a button is for. Comes right after Released. */
	Clicked,
};

struct FButtonEvent
{
	FEntity Button;
	EButtonEvent Type = EButtonEvent::Clicked;
};

/** The mouse in a frame, as the user interface sees it. */
struct FWidgetPointer
{
	/** The screen the interface is laid out on, in the unit of Position. */
	glm::vec2 ScreenSize{0.0f};
	/** From the screen's top left; none without a cursor, as when the game has captured the mouse. */
	std::optional<glm::vec2> Position;
	/** The left mouse button: whether it is down, and whether it went down or up in this frame. */
	bool bDown = false;
	bool bPressed = false;
	bool bReleased = false;
};

/**
 * Follows the mouse over the scene's buttons while a game plays: which one it is on, and which one it holds down. It
 * keeps that in each button's State, which is drawn, and lists what happened for the game's code.
 *
 * The mouse is on the button of the widget it points at (FindWidgetAt): the widget itself, or the closest above it that
 * is a button. So a button's text belongs to the button, and what covers a button keeps the mouse off it. Buttons that
 * are not enabled take the mouse, but nothing happens to them. Those in the world (EWidgetSpace) take it behind walls
 * too: what meshes hide is only known where they are drawn.
 */
class FWidgetInput
{
public:
	/** Once per frame, before the game's code runs. */
	void Update(FScene& Scene, const FWidgetPointer& Pointer);

	/** What happened in the latest update, in order. The buttons exist then; code that hears of it may destroy them. */
	const std::vector<FButtonEvent>& GetEvents() const { return Events; }
	/** Grows with each update, so that who passes the events on knows which are new. */
	uint64 GetUpdateCount() const { return UpdateCount; }

	/**
	 * Whether the left mouse button is the interface's in this frame, rather than the game's: it is from when it goes
	 * down on a button to when it comes up, that frame included.
	 */
	bool HasPress() const { return bHasPress; }

private:
	FEntity Hovered = NullEntity;
	FEntity Held = NullEntity;
	std::vector<FButtonEvent> Events;
	uint64 UpdateCount = 0;
	bool bHasPress = false;
	/** The mouse button that went down on a button is still down. */
	bool bKeepsPress = false;
};
