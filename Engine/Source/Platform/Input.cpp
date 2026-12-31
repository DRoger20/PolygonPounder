#include "Platform/Input.h"

#include <algorithm>
#include <cmath>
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

constexpr const char* GamepadButtonNames[] = {"FaceBottom",
											  "FaceRight",
											  "FaceLeft",
											  "FaceTop",
											  "LeftShoulder",
											  "RightShoulder",
											  "LeftTrigger",
											  "RightTrigger",
											  "SpecialLeft",
											  "SpecialRight",
											  "LeftThumbstick",
											  "RightThumbstick",
											  "DPadUp",
											  "DPadDown",
											  "DPadLeft",
											  "DPadRight"};
static_assert(std::size(GamepadButtonNames) == static_cast<size_t>(EGamepadButton::Count), "Every button needs a name");

constexpr const char* GamepadAxisNames[] = {"LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"};
static_assert(std::size(GamepadAxisNames) == static_cast<size_t>(EGamepadAxis::Count), "Every axis needs a name");

/** How far a trigger is pulled when it goes down, and up again: apart, so that it does not flicker between them. */
constexpr float TriggerPress = 0.3f;
constexpr float TriggerRelease = 0.2f;

/** How far a stick has to go to be in use, and how many pixels the cursor, which a bump against the table moves too. */
constexpr float MinUsedAxis = 0.3f;
constexpr double MinUsedCursorTravel = 8.0;

template <typename ButtonType, size_t N>
bool FindName(const char* const (&Names)[N], size_t First, std::string_view Text, ButtonType& OutButton)
{
	for (size_t Index = First; Index < N; ++Index)
	{
		if (Text == Names[Index])
		{
			OutButton = static_cast<ButtonType>(Index);
			return true;
		}
	}
	return false;
}
} // namespace

const char* LexToString(EKey Key)
{
	return Key < EKey::Count ? KeyNames[static_cast<size_t>(Key)] : "Unknown";
}

const char* LexToString(EMouseButton Button)
{
	return Button < EMouseButton::Count ? MouseButtonNames[static_cast<size_t>(Button)] : "Unknown";
}

const char* LexToString(EGamepadButton Button)
{
	return Button < EGamepadButton::Count ? GamepadButtonNames[static_cast<size_t>(Button)] : "Unknown";
}

const char* LexToString(EGamepadAxis Axis)
{
	return Axis < EGamepadAxis::Count ? GamepadAxisNames[static_cast<size_t>(Axis)] : "Unknown";
}

bool LexFromString(std::string_view Text, EKey& OutKey)
{
	return FindName(KeyNames, 1, Text, OutKey);
}

bool LexFromString(std::string_view Text, EMouseButton& OutButton)
{
	return FindName(MouseButtonNames, 0, Text, OutButton);
}

bool LexFromString(std::string_view Text, EGamepadButton& OutButton)
{
	return FindName(GamepadButtonNames, 0, Text, OutButton);
}

bool LexFromString(std::string_view Text, EGamepadAxis& OutAxis)
{
	return FindName(GamepadAxisNames, 0, Text, OutAxis);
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
void FInputState::FButtonSet<N>::Ignore(size_t Index, bool bWasDown)
{
	Down[Index] = false;
	Pressed[Index] = false;
	Released[Index] = bWasDown;
}

void FInputState::BeginFrame()
{
	Keys.ClearEdges();
	MouseButtons.ClearEdges();
	GamepadButtons.ClearEdges();
	CursorDelta = glm::dvec2(0.0);
	Scroll = glm::dvec2(0.0);
}

void FInputState::ReleaseAll()
{
	Keys.ReleaseAll();
	MouseButtons.ReleaseAll();
	GamepadButtons.ReleaseAll();
	GamepadAxes.fill(0.0f);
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
	bGamepadConnected = Source.bGamepadConnected;
}

void FInputState::SetKey(EKey Key, bool bDown)
{
	if (Key == EKey::Unknown || Key >= EKey::Count)
	{
		return;
	}
	Keys.Set(static_cast<size_t>(Key), bDown);
	bUsingGamepad = bUsingGamepad && !bDown;
}

void FInputState::SetMouseButton(EMouseButton Button, bool bDown)
{
	if (Button >= EMouseButton::Count)
	{
		return;
	}
	MouseButtons.Set(static_cast<size_t>(Button), bDown);
	bUsingGamepad = bUsingGamepad && !bDown;
}

void FInputState::SetGamepadConnected(bool bConnected)
{
	if (!bConnected)
	{
		GamepadButtons.ReleaseAll();
		GamepadAxes.fill(0.0f);
		bUsingGamepad = false;
	}
	bGamepadConnected = bConnected;
}

void FInputState::SetGamepadButton(EGamepadButton Button, bool bDown)
{
	if (Button == EGamepadButton::LeftTrigger || Button == EGamepadButton::RightTrigger)
	{
		SetGamepadAxis(Button == EGamepadButton::LeftTrigger ? EGamepadAxis::LeftTrigger : EGamepadAxis::RightTrigger,
					   bDown ? 1.0f : 0.0f);
	}
	else if (Button < EGamepadButton::Count)
	{
		GamepadButtons.Set(static_cast<size_t>(Button), bDown);
		if (bDown)
		{
			UseGamepad();
		}
	}
}

void FInputState::SetGamepadAxis(EGamepadAxis Axis, float Value)
{
	if (Axis >= EGamepadAxis::Count)
	{
		return;
	}
	const bool bLeftTrigger = Axis == EGamepadAxis::LeftTrigger;
	const bool bTrigger = bLeftTrigger || Axis == EGamepadAxis::RightTrigger;
	const float Used = std::isfinite(Value) ? std::clamp(Value, bTrigger ? 0.0f : -1.0f, 1.0f) : 0.0f;
	GamepadAxes[static_cast<size_t>(Axis)] = Used;
	if (bTrigger)
	{
		const size_t Button =
			static_cast<size_t>(bLeftTrigger ? EGamepadButton::LeftTrigger : EGamepadButton::RightTrigger);
		GamepadButtons.Set(Button, Used >= (GamepadButtons.Down[Button] ? TriggerRelease : TriggerPress));
	}
	if (std::abs(Used) >= MinUsedAxis)
	{
		UseGamepad();
	}
}

void FInputState::UseGamepad()
{
	bGamepadConnected = true;
	bUsingGamepad = true;
	CursorAtRest = CursorPosition;
}

void FInputState::IgnoreKey(EKey Key, bool bWasDown)
{
	if (Key < EKey::Count)
	{
		Keys.Ignore(static_cast<size_t>(Key), bWasDown);
	}
}

void FInputState::IgnoreMouseButton(EMouseButton Button, bool bWasDown)
{
	if (Button < EMouseButton::Count)
	{
		MouseButtons.Ignore(static_cast<size_t>(Button), bWasDown);
	}
}

void FInputState::IgnoreGamepadButton(EGamepadButton Button, bool bWasDown)
{
	if (Button < EGamepadButton::Count)
	{
		GamepadButtons.Ignore(static_cast<size_t>(Button), bWasDown);
	}
}

void FInputState::CropScreen(const glm::dvec2& TopLeft, const glm::dvec2& Size)
{
	CursorPosition -= TopLeft;
	CursorAtRest -= TopLeft;
	ScreenSize = Size;
}

void FInputState::SetCursorPosition(const glm::dvec2& NewPosition)
{
	// The first sample only establishes the position; otherwise the initial delta would be a huge jump.
	if (bHasCursorPosition)
	{
		CursorDelta += NewPosition - CursorPosition;
		bUsingGamepad = bUsingGamepad && glm::distance(NewPosition, CursorAtRest) < MinUsedCursorTravel;
	}
	else
	{
		CursorAtRest = NewPosition;
	}
	CursorPosition = NewPosition;
	bHasCursorPosition = true;
}

void FInputState::AddScroll(const glm::dvec2& Offset)
{
	Scroll += Offset;
	bUsingGamepad = bUsingGamepad && Offset == glm::dvec2(0.0);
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

bool FInputState::IsGamepadButtonDown(EGamepadButton Button) const
{
	return Button < EGamepadButton::Count && GamepadButtons.Down[static_cast<size_t>(Button)];
}

bool FInputState::WasGamepadButtonPressed(EGamepadButton Button) const
{
	return Button < EGamepadButton::Count && GamepadButtons.Pressed[static_cast<size_t>(Button)];
}

bool FInputState::WasGamepadButtonReleased(EGamepadButton Button) const
{
	return Button < EGamepadButton::Count && GamepadButtons.Released[static_cast<size_t>(Button)];
}

float FInputState::GetGamepadAxis(EGamepadAxis Axis) const
{
	return Axis < EGamepadAxis::Count ? GamepadAxes[static_cast<size_t>(Axis)] : 0.0f;
}
