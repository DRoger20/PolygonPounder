#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>

#include <array>
#include <string_view>

/** Platform independent key identifiers. */
enum class EKey : uint8
{
	Unknown,
	A,
	B,
	C,
	D,
	E,
	F,
	G,
	H,
	I,
	J,
	K,
	L,
	M,
	N,
	O,
	P,
	Q,
	R,
	S,
	T,
	U,
	V,
	W,
	X,
	Y,
	Z,
	Num0,
	Num1,
	Num2,
	Num3,
	Num4,
	Num5,
	Num6,
	Num7,
	Num8,
	Num9,
	F1,
	F2,
	F3,
	F4,
	F5,
	F6,
	F7,
	F8,
	F9,
	F10,
	F11,
	F12,
	Space,
	Escape,
	Enter,
	Tab,
	Backspace,
	Delete,
	Left,
	Right,
	Up,
	Down,
	LeftShift,
	RightShift,
	LeftControl,
	RightControl,
	LeftAlt,
	RightAlt,
	Count
};

enum class EMouseButton : uint8
{
	Left,
	Right,
	Middle,
	Count
};

/**
 * The buttons of a gamepad, by where they are, since what is on them differs: FaceBottom is A on an Xbox gamepad and
 * the cross on a PlayStation one, SpecialLeft is View or Create, and SpecialRight Menu or Options. The triggers are
 * buttons too, which go down some way into their axes.
 */
enum class EGamepadButton : uint8
{
	FaceBottom,
	FaceRight,
	FaceLeft,
	FaceTop,
	LeftShoulder,
	RightShoulder,
	LeftTrigger,
	RightTrigger,
	SpecialLeft,
	SpecialRight,
	LeftThumbstick,
	RightThumbstick,
	DPadUp,
	DPadDown,
	DPadLeft,
	DPadRight,
	Count
};

/** What moves on a gamepad: the sticks from -1 to 1, right and up being positive, and the triggers from 0 to 1. */
enum class EGamepadAxis : uint8
{
	LeftX,
	LeftY,
	RightX,
	RightY,
	LeftTrigger,
	RightTrigger,
	Count
};

/** The enumerator's name, as the C# enums of the same names spell it ("Space", "Left", "DPadUp", "LeftX"). */
const char* LexToString(EKey Key);
const char* LexToString(EMouseButton Button);
const char* LexToString(EGamepadButton Button);
const char* LexToString(EGamepadAxis Axis);

/** Parse the names LexToString returns (not Unknown or Count). Return false, leaving Out alone, for any other text. */
bool LexFromString(std::string_view Text, EKey& OutKey);
bool LexFromString(std::string_view Text, EMouseButton& OutButton);
bool LexFromString(std::string_view Text, EGamepadButton& OutButton);
bool LexFromString(std::string_view Text, EGamepadAxis& OutAxis);

/**
 * Per-frame input snapshot. Call BeginFrame once per frame before feeding events: "pressed" and "released"
 * edges, the cursor delta and the scroll amount only live for a single frame.
 */
class FInputState
{
public:
	/** Clears one-frame state (edges, cursor delta, scroll). Held state is kept. */
	void BeginFrame();

	/**
	 * Releases every held key and button (generating release edges), and lets go of the gamepad's sticks and triggers.
	 * Use when the window loses focus.
	 */
	void ReleaseAll();

	/**
	 * Mirrors Source while bPass. Otherwise it reads as if nothing were touched: what was held is released (with one
	 * release edge), and the cursor is nowhere (HasCursorPosition): it reads as where it was, without moving or
	 * scrolling. For input that belongs to one receiver only some of the time, such as a game playing in the editor's
	 * viewport. Call it once per frame, after Source has been updated.
	 */
	void Follow(const FInputState& Source, bool bPass);

	void SetKey(EKey Key, bool bDown);
	void SetMouseButton(EMouseButton Button, bool bDown);
	void SetCursorPosition(const glm::dvec2& NewPosition);
	/** The size of the screen the cursor moves over, in the unit of its position. */
	void SetScreenSize(const glm::dvec2& Size) { ScreenSize = Size; }
	/**
	 * Makes a part of the screen the whole of it, as the editor's viewport is for the game playing in it: the cursor
	 * is then measured from the part's top left. Movement stays what it was. After Follow, which undoes it.
	 */
	void CropScreen(const glm::dvec2& TopLeft, const glm::dvec2& Size);
	/** The next cursor position only sets where the cursor is, as the first one does: the jump to it is no movement. */
	void ForgetCursorPosition() { bHasCursorPosition = false; }
	void AddScroll(const glm::dvec2& Offset);
	/** Whether there is a gamepad. One that goes lets go of everything first. */
	void SetGamepadConnected(bool bConnected);
	/** The triggers go all the way with their buttons. Whatever is held on a gamepad says that there is one. */
	void SetGamepadButton(EGamepadButton Button, bool bDown);
	/** Values outside of the axis's range are cut off, and what is no number is 0. */
	void SetGamepadAxis(EGamepadAxis Axis, float Value);
	/**
	 * Reads as if the button were not touched, in this frame neither, for one whose press belongs to someone else. With
	 * bWasDown it goes up in this frame, for whoever reads this and has seen it down until now.
	 */
	void IgnoreKey(EKey Key, bool bWasDown = false);
	void IgnoreMouseButton(EMouseButton Button, bool bWasDown = false);
	void IgnoreGamepadButton(EGamepadButton Button, bool bWasDown = false);

	bool IsKeyDown(EKey Key) const;
	bool WasKeyPressed(EKey Key) const;
	bool WasKeyReleased(EKey Key) const;

	bool IsMouseButtonDown(EMouseButton Button) const;
	bool WasMouseButtonPressed(EMouseButton Button) const;
	bool WasMouseButtonReleased(EMouseButton Button) const;

	const glm::dvec2& GetCursorPosition() const { return CursorPosition; }
	/** Whether the cursor is on the screen, as far as is known: not before it has moved, nor once the window has lost
	 * it. */
	bool HasCursorPosition() const { return bHasCursorPosition; }

	/** The screen's size, or 0 x 0 while nobody has said it. */
	const glm::dvec2& GetScreenSize() const { return ScreenSize; }

	/** Cursor movement accumulated since BeginFrame. */
	const glm::dvec2& GetCursorDelta() const { return CursorDelta; }

	const glm::dvec2& GetScroll() const { return Scroll; }

	/** Whether a gamepad is connected. Several read as one: any of them plays. */
	bool IsGamepadConnected() const { return bGamepadConnected; }
	bool IsGamepadButtonDown(EGamepadButton Button) const;
	bool WasGamepadButtonPressed(EGamepadButton Button) const;
	bool WasGamepadButtonReleased(EGamepadButton Button) const;
	float GetGamepadAxis(EGamepadAxis Axis) const;
	/**
	 * Whether the player used a gamepad last, rather than the keyboard and mouse: which buttons to tell them of. A
	 * mouse that is only nudged was not used.
	 */
	bool IsUsingGamepad() const { return bUsingGamepad; }

private:
	template <size_t N>
	struct FButtonSet
	{
		std::array<bool, N> Down{};
		std::array<bool, N> Pressed{};
		std::array<bool, N> Released{};

		void Set(size_t Index, bool bIsDown);
		void ClearEdges();
		void ReleaseAll();
		void Ignore(size_t Index, bool bWasDown);
	};

	/** The player has something on a gamepad in hand. */
	void UseGamepad();

	FButtonSet<static_cast<size_t>(EKey::Count)> Keys;
	FButtonSet<static_cast<size_t>(EMouseButton::Count)> MouseButtons;
	FButtonSet<static_cast<size_t>(EGamepadButton::Count)> GamepadButtons;
	std::array<float, static_cast<size_t>(EGamepadAxis::Count)> GamepadAxes{};
	glm::dvec2 CursorPosition{0.0};
	glm::dvec2 CursorDelta{0.0};
	glm::dvec2 Scroll{0.0};
	glm::dvec2 ScreenSize{0.0};
	bool bHasCursorPosition = false;
	/** Where the cursor was when a gamepad was used last. */
	glm::dvec2 CursorAtRest{0.0};
	bool bGamepadConnected = false;
	bool bUsingGamepad = false;
};
