#include "Runtime/GameInput.h"

#include <glm/glm.hpp>

#include <cmath>

namespace
{
/** How far the stick is pushed to go to the next button, and how far it comes back before it can again. */
constexpr float StickPush = 0.6f;
constexpr float StickRelease = 0.3f;

struct FDirectionKey
{
	EKey Key;
	EGamepadButton Button;
	int32 X;
	int32 Y;
};

constexpr FDirectionKey DirectionKeys[] = {{EKey::Up, EGamepadButton::DPadUp, 0, -1},
										   {EKey::Down, EGamepadButton::DPadDown, 0, 1},
										   {EKey::Left, EGamepadButton::DPadLeft, -1, 0},
										   {EKey::Right, EGamepadButton::DPadRight, 1, 0}};

/** Whether a menu that had a key still has it: from one that it took until that comes up, that frame included. */
bool KeepsKey(bool bTaken, bool bDown, bool bPressed, bool bReleased)
{
	return bTaken && (bReleased || (bDown && !bPressed));
}
} // namespace

FGameInputSystem::FGameInputSystem(const FInputState& InSource, const FEngineLoop& InLoop)
	: Source(InSource), Loop(InLoop)
{
	// A stick that is held as a scene begins has not been pushed in it.
	ReadStick();
}

FWidgetPointer FGameInputSystem::ReadPointer() const
{
	FWidgetPointer Pointer;
	const glm::dvec2& Cursor = Source.GetCursorPosition();
	const glm::dvec2& Screen = Source.GetScreenSize();
	Pointer.ScreenSize = glm::vec2(Screen);
	if (Source.HasCursorPosition() && !Loop.WantsMouseCapture() &&
		glm::all(glm::greaterThanEqual(Cursor, glm::dvec2(0.0))) && glm::all(glm::lessThan(Cursor, Screen)))
	{
		Pointer.Position = glm::vec2(Cursor);
	}
	Pointer.bDown = Source.IsMouseButtonDown(EMouseButton::Left);
	Pointer.bPressed = Source.WasMouseButtonPressed(EMouseButton::Left);
	Pointer.bReleased = Source.WasMouseButtonReleased(EMouseButton::Left);
	return Pointer;
}

FWidgetKeys FGameInputSystem::ReadKeys()
{
	FWidgetKeys Keys;
	Keys.Direction = ReadStick();
	for (const FDirectionKey& Direction : DirectionKeys)
	{
		if (Source.WasKeyPressed(Direction.Key) || Source.WasGamepadButtonPressed(Direction.Button))
		{
			Keys.Direction = glm::ivec2(Direction.X, Direction.Y);
		}
	}
	for (const EKey Key : {EKey::Enter, EKey::Space})
	{
		Keys.bDown |= Source.IsKeyDown(Key);
		Keys.bPressed |= Source.WasKeyPressed(Key);
		Keys.bReleased |= Source.WasKeyReleased(Key);
	}
	Keys.bDown |= Source.IsGamepadButtonDown(EGamepadButton::FaceBottom);
	Keys.bPressed |= Source.WasGamepadButtonPressed(EGamepadButton::FaceBottom);
	Keys.bReleased |= Source.WasGamepadButtonReleased(EGamepadButton::FaceBottom);
	return Keys;
}

glm::ivec2 FGameInputSystem::ReadStick()
{
	const glm::vec2 Stick(Source.GetGamepadAxis(EGamepadAxis::LeftX), -Source.GetGamepadAxis(EGamepadAxis::LeftY));
	if (StickDirection != glm::ivec2(0) && glm::dot(Stick, glm::vec2(StickDirection)) >= StickRelease)
	{
		return glm::ivec2(0);
	}
	StickDirection = glm::ivec2(0);
	const int32 Axis = std::abs(Stick.x) > std::abs(Stick.y) ? 0 : 1;
	if (std::abs(Stick[Axis]) >= StickPush)
	{
		StickDirection[Axis] = Stick[Axis] > 0.0f ? 1 : -1;
	}
	return StickDirection;
}

void FGameInputSystem::TakeMenuInput(const FInputState& Previous)
{
	const bool bHasKeys = WidgetInput.HasKeys();
	for (size_t Index = 0; Index < MenuKeys.size(); ++Index)
	{
		const EKey Key = MenuKeys[Index];
		TakenKeys[Index] =
			bHasKeys ||
			KeepsKey(TakenKeys[Index], Source.IsKeyDown(Key), Source.WasKeyPressed(Key), Source.WasKeyReleased(Key));
		if (TakenKeys[Index])
		{
			Input.IgnoreKey(Key, Previous.IsKeyDown(Key));
		}
	}
	for (size_t Index = 0; Index < MenuButtons.size(); ++Index)
	{
		const EGamepadButton Button = MenuButtons[Index];
		TakenButtons[Index] = bHasKeys || KeepsKey(TakenButtons[Index],
												   Source.IsGamepadButtonDown(Button),
												   Source.WasGamepadButtonPressed(Button),
												   Source.WasGamepadButtonReleased(Button));
		if (TakenButtons[Index])
		{
			Input.IgnoreGamepadButton(Button, Previous.IsGamepadButtonDown(Button));
		}
	}
	if (bHasKeys)
	{
		Input.SetGamepadAxis(EGamepadAxis::LeftX, 0.0f);
		Input.SetGamepadAxis(EGamepadAxis::LeftY, 0.0f);
	}
}

void FGameInputSystem::OnBeginFrame(FScene& Scene)
{
	WidgetInput.Update(Scene, ReadPointer(), ReadKeys());

	const FInputState Previous = Input;
	Input = Source;
	if (WidgetInput.HasPress())
	{
		Input.IgnoreMouseButton(EMouseButton::Left);
	}
	TakeMenuInput(Previous);
}
