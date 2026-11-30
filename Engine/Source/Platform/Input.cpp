#include "Platform/Input.h"

template <size_t N>
void FInputState::FButtonSet<N>::Set(size_t Index, bool bIsDown)
{
	if (Down[Index] == bIsDown)
	{
		return;
	}
	Down[Index] = bIsDown;
	(bIsDown ? Pressed : Released)[Index] = true;
}

template <size_t N>
void FInputState::FButtonSet<N>::ClearEdges()
{
	Pressed.fill(false);
	Released.fill(false);
}

template <size_t N>
void FInputState::FButtonSet<N>::ReleaseAll()
{
	for (size_t Index = 0; Index < N; ++Index)
	{
		Set(Index, false);
	}
}

void FInputState::BeginFrame()
{
	Keys.ClearEdges();
	MouseButtons.ClearEdges();
	CursorDelta = glm::dvec2(0.0);
	Scroll = glm::dvec2(0.0);
}

void FInputState::ReleaseAll()
{
	Keys.ReleaseAll();
	MouseButtons.ReleaseAll();
}

void FInputState::Follow(const FInputState& Source, bool bPass)
{
	if (bPass)
	{
		*this = Source;
		return;
	}
	BeginFrame();
	ReleaseAll();
}

void FInputState::SetKey(EKey Key, bool bDown)
{
	if (Key == EKey::Unknown || Key >= EKey::Count)
	{
		return;
	}
	Keys.Set(static_cast<size_t>(Key), bDown);
}

void FInputState::SetMouseButton(EMouseButton Button, bool bDown)
{
	if (Button >= EMouseButton::Count)
	{
		return;
	}
	MouseButtons.Set(static_cast<size_t>(Button), bDown);
}

void FInputState::SetCursorPosition(const glm::dvec2& NewPosition)
{
	// The first sample only establishes the position; otherwise the initial delta would be a huge jump.
	if (bHasCursorPosition)
	{
		CursorDelta += NewPosition - CursorPosition;
	}
	CursorPosition = NewPosition;
	bHasCursorPosition = true;
}

void FInputState::AddScroll(const glm::dvec2& Offset)
{
	Scroll += Offset;
}

bool FInputState::IsKeyDown(EKey Key) const
{
	return Key < EKey::Count && Keys.Down[static_cast<size_t>(Key)];
}

bool FInputState::WasKeyPressed(EKey Key) const
{
	return Key < EKey::Count && Keys.Pressed[static_cast<size_t>(Key)];
}

bool FInputState::WasKeyReleased(EKey Key) const
{
	return Key < EKey::Count && Keys.Released[static_cast<size_t>(Key)];
}

bool FInputState::IsMouseButtonDown(EMouseButton Button) const
{
	return Button < EMouseButton::Count && MouseButtons.Down[static_cast<size_t>(Button)];
}

bool FInputState::WasMouseButtonPressed(EMouseButton Button) const
{
	return Button < EMouseButton::Count && MouseButtons.Pressed[static_cast<size_t>(Button)];
}

bool FInputState::WasMouseButtonReleased(EMouseButton Button) const
{
	return Button < EMouseButton::Count && MouseButtons.Released[static_cast<size_t>(Button)];
}
