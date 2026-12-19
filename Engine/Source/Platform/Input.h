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

/** The enumerator's name, as the C# Key and MouseButton enums spell it ("Space", "LeftShift", "Left"). */
const char* LexToString(EKey Key);
const char* LexToString(EMouseButton Button);

/** Parse the names LexToString returns (not Unknown or Count). Return false, leaving Out alone, for any other text. */
bool LexFromString(std::string_view Text, EKey& OutKey);
bool LexFromString(std::string_view Text, EMouseButton& OutButton);

/**
 * Per-frame input snapshot. Call BeginFrame once per frame before feeding events: "pressed" and "released"
 * edges, the cursor delta and the scroll amount only live for a single frame.
 */
class FInputState
{
public:
	/** Clears one-frame state (edges, cursor delta, scroll). Held state is kept. */
	void BeginFrame();

	/** Releases every held key and button (generating release edges). Use when the window loses focus. */
	void ReleaseAll();

	/**
	 * Mirrors Source while bPass. Otherwise it reads as if nothing were touched: what was held is released (with one
	 * release edge), and the cursor stays where it was without moving or scrolling. For input that belongs to one
	 * receiver only some of the time, such as a game playing in the editor's viewport. Call it once per frame, after
	 * Source has been updated.
	 */
	void Follow(const FInputState& Source, bool bPass);

	void SetKey(EKey Key, bool bDown);
	void SetMouseButton(EMouseButton Button, bool bDown);
	void SetCursorPosition(const glm::dvec2& NewPosition);
	/** The next cursor position only sets where the cursor is, as the first one does: the jump to it is no movement. */
	void ForgetCursorPosition() { bHasCursorPosition = false; }
	void AddScroll(const glm::dvec2& Offset);

	bool IsKeyDown(EKey Key) const;
	bool WasKeyPressed(EKey Key) const;
	bool WasKeyReleased(EKey Key) const;

	bool IsMouseButtonDown(EMouseButton Button) const;
	bool WasMouseButtonPressed(EMouseButton Button) const;
	bool WasMouseButtonReleased(EMouseButton Button) const;

	const glm::dvec2& GetCursorPosition() const { return CursorPosition; }

	/** Cursor movement accumulated since BeginFrame. */
	const glm::dvec2& GetCursorDelta() const { return CursorDelta; }

	const glm::dvec2& GetScroll() const { return Scroll; }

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
	};

	FButtonSet<static_cast<size_t>(EKey::Count)> Keys;
	FButtonSet<static_cast<size_t>(EMouseButton::Count)> MouseButtons;
	glm::dvec2 CursorPosition{0.0};
	glm::dvec2 CursorDelta{0.0};
	glm::dvec2 Scroll{0.0};
	bool bHasCursorPosition = false;
};
