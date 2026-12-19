#include "Platform/Input.h"

#include <iterator>

namespace
{
// In enumerator order; Count is checked against the enum.
constexpr const char* KeyNames[] = {
	"Unknown", "A",		  "B",	   "C",	   "D",		"E",		 "F",		   "G",			  "H",
	"I",	   "J",		  "K",	   "L",	   "M",		"N",		 "O",		   "P",			  "Q",
	"R",	   "S",		  "T",	   "U",	   "V",		"W",		 "X",		   "Y",			  "Z",
	"Num0",	   "Num1",	  "Num2",  "Num3", "Num4",	"Num5",		 "Num6",	   "Num7",		  "Num8",
	"Num9",	   "F1",	  "F2",	   "F3",   "F4",	"F5",		 "F6",		   "F7",		  "F8",
	"F9",	   "F10",	  "F11",   "F12",  "Space", "Escape",	 "Enter",	   "Tab",		  "Backspace",
	"Delete",  "Left",	  "Right", "Up",   "Down",	"LeftShift", "RightShift", "LeftControl", "RightControl",
	"LeftAlt", "RightAlt"};
static_assert(std::size(KeyNames) == static_cast<size_t>(EKey::Count), "Every key needs a name");

constexpr const char* MouseButtonNames[] = {"Left", "Right", "Middle"};
static_assert(std::size(MouseButtonNames) == static_cast<size_t>(EMouseButton::Count), "Every button needs a name");
} // namespace

const char* LexToString(EKey Key)
{
	return Key < EKey::Count ? KeyNames[static_cast<size_t>(Key)] : "Unknown";
}

const char* LexToString(EMouseButton Button)
{
	return Button < EMouseButton::Count ? MouseButtonNames[static_cast<size_t>(Button)] : "Unknown";
}

bool LexFromString(std::string_view Text, EKey& OutKey)
{
	for (size_t Index = 1; Index < std::size(KeyNames); ++Index)
	{
		if (Text == KeyNames[Index])
		{
			OutKey = static_cast<EKey>(Index);
			return true;
		}
	}
	return false;
}

bool LexFromString(std::string_view Text, EMouseButton& OutButton)
{
	for (size_t Index = 0; Index < std::size(MouseButtonNames); ++Index)
	{
		if (Text == MouseButtonNames[Index])
		{
			OutButton = static_cast<EMouseButton>(Index);
			return true;
		}
	}
	return false;
}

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

template <size_t N>
void FInputState::FButtonSet<N>::Ignore(size_t Index)
{
	Down[Index] = false;
	Pressed[Index] = false;
	Released[Index] = false;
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
	ForgetCursorPosition();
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

void FInputState::IgnoreMouseButton(EMouseButton Button)
{
	if (Button < EMouseButton::Count)
	{
		MouseButtons.Ignore(static_cast<size_t>(Button));
	}
}

void FInputState::CropScreen(const glm::dvec2& TopLeft, const glm::dvec2& Size)
{
	CursorPosition -= TopLeft;
	ScreenSize = Size;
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
