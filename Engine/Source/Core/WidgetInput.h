#pragma once

#include "Core/Scene.h"

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

struct FWidgetRect;

/** What the player did to a button (FButtonComponent) in a frame, with the mouse, a gamepad or the keys. */
enum class EButtonEvent : uint8
{
	/** The cursor came onto it, or left it; or it is the chosen one now, or no longer. */
	Hovered,
	Unhovered,
	/** The left mouse button went down on it; and then up, wherever the cursor is by then. */
	Pressed,
	Released,
	/** Released with the cursor on it, which is what a button is for. Comes right after Released. */
	Clicked,
};

/** Its name as the entry has it. */
const char* LexToString(EButtonEvent Event);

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

/** What a gamepad or the keyboard does to the user interface in a frame. */
struct FWidgetKeys
{
	/** The way to go from the chosen button in this frame, or none: 1 or -1 in x or y, right and down being positive.
	 */
	glm::ivec2 Direction{0};
	/** What presses the chosen button: whether it is down, and whether it went down or up in this frame. */
	bool bDown = false;
	bool bPressed = false;
	bool bReleased = false;
};

/**
 * Follows the player over the scene's buttons while a game plays: which one the mouse is on, and which one is held
 * down. It keeps that in each button's State, which is drawn, and lists what happened for the game's code.
 *
 * The mouse is on the button of the widget it points at (FindWidgetAt): the widget itself, or the closest above it that
 * is a button. So a button's text belongs to the button, and what covers a button keeps the mouse off it. Buttons that
 * are not enabled take the mouse, but nothing happens to them. Those in the world (EWidgetSpace) take it behind walls
 * too: what meshes hide is only known where they are drawn.
 *
 * With a gamepad or the keys, one button is chosen at a time, and what happens to it is the same as under the mouse.
 * That goes on while a button with bDefaultFocus can be seen on the screen: it begins there, and goes from button to
 * button in the directions asked for. Those that are not enabled, are outside of the screen or are covered in their
 * middle, as by a dialog over the menu, are left out. The mouse takes over when it moves or presses, and gives way when
 * a key does something: the first one then only shows which button is chosen, unless the mouse was on one.
 */
class FWidgetInput
{
public:
	/** Once per frame, before the game's code runs. */
	void Update(FScene& Scene, const FWidgetPointer& Pointer, const FWidgetKeys& Keys = {});

	/** What happened in the latest update, in order. The buttons exist then; code that hears of it may destroy them. */
	const std::vector<FButtonEvent>& GetEvents() const { return Events; }
	/** Grows with each update, so that who passes the events on knows which are new. */
	uint64 GetUpdateCount() const { return UpdateCount; }

	/**
	 * Whether the left mouse button is the interface's in this frame, rather than the game's: it is from when it goes
	 * down on a button to when it comes up, that frame included.
	 */
	bool HasPress() const { return bHasPress; }
	/** Whether what FWidgetKeys is made of is the interface's in this frame: buttons can be chosen with it. */
	bool HasKeys() const { return bHasKeys; }

private:
	/**
	 * Finds out who has the buttons in this frame, the mouse or the keys, and goes where the keys say. UnderPointer is
	 * the button that the mouse is on. Returns whether the keys may press the chosen button: it was shown before.
	 */
	bool Choose(const std::vector<FWidgetRect>& Choices,
				const FWidgetPointer& Pointer,
				const FWidgetKeys& Keys,
				FEntity UnderPointer);

	FEntity Hovered = NullEntity;
	FEntity Held = NullEntity;
	/** The button that the keys choose, shown or not. */
	FEntity Focused = NullEntity;
	/** Where the cursor was when a key did something last, or when it appeared. */
	std::optional<glm::vec2> PointerAtRest;
	std::vector<FButtonEvent> Events;
	uint64 UpdateCount = 0;
	/** The mouse is what the player has in hand, not the keys. */
	bool bUsesPointer = false;
	bool bHeldByKeys = false;
	bool bHasKeys = false;
	bool bHasPress = false;
	/** The mouse button that went down on a button is still down. */
	bool bKeepsPress = false;
};
