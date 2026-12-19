#include "Runtime/GameInput.h"

#include <glm/glm.hpp>

void FGameInputSystem::OnBeginFrame(FScene& Scene)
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
	WidgetInput.Update(Scene, Pointer);

	Input = Source;
	if (WidgetInput.HasPress())
	{
		Input.IgnoreMouseButton(EMouseButton::Left);
	}
}
