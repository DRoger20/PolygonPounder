#include "Gameplay/PlayerInput.h"

#include "Core/Project.h"

#include <algorithm>

namespace
{
struct FNamedKey
{
	const char* Name;
	FKey Key;
};

/** The keys that are not the keyboard's, with Unreal's names. */
constexpr FNamedKey NamedKeys[] = {
	{"LeftMouseButton", EMouseButton::Left},
	{"RightMouseButton", EMouseButton::Right},
	{"MiddleMouseButton", EMouseButton::Middle},
	{"MouseX", FKey::MouseX()},
	{"MouseY", FKey::MouseY()},
	{"MouseWheelAxis", FKey::MouseWheelAxis()},
	{"Gamepad_FaceButton_Bottom", EGamepadButton::FaceBottom},
	{"Gamepad_FaceButton_Right", EGamepadButton::FaceRight},
	{"Gamepad_FaceButton_Left", EGamepadButton::FaceLeft},
	{"Gamepad_FaceButton_Top", EGamepadButton::FaceTop},
	{"Gamepad_LeftShoulder", EGamepadButton::LeftShoulder},
	{"Gamepad_RightShoulder", EGamepadButton::RightShoulder},
	{"Gamepad_LeftTrigger", EGamepadButton::LeftTrigger},
	{"Gamepad_RightTrigger", EGamepadButton::RightTrigger},
	{"Gamepad_Special_Left", EGamepadButton::SpecialLeft},
	{"Gamepad_Special_Right", EGamepadButton::SpecialRight},
	{"Gamepad_LeftThumbstick", EGamepadButton::LeftThumbstick},
	{"Gamepad_RightThumbstick", EGamepadButton::RightThumbstick},
	{"Gamepad_DPad_Up", EGamepadButton::DPadUp},
	{"Gamepad_DPad_Down", EGamepadButton::DPadDown},
	{"Gamepad_DPad_Left", EGamepadButton::DPadLeft},
	{"Gamepad_DPad_Right", EGamepadButton::DPadRight},
	{"Gamepad_LeftX", EGamepadAxis::LeftX},
	{"Gamepad_LeftY", EGamepadAxis::LeftY},
	{"Gamepad_RightX", EGamepadAxis::RightX},
	{"Gamepad_RightY", EGamepadAxis::RightY},
	{"Gamepad_LeftTriggerAxis", EGamepadAxis::LeftTrigger},
	{"Gamepad_RightTriggerAxis", EGamepadAxis::RightTrigger},
};
} // namespace

// ---- FKey ----

FKey FKey::FromName(std::string_view Name)
{
	EKey Key = EKey::Unknown;
	if (LexFromString(Name, Key))
	{
		return FKey(Key);
	}
	for (const FNamedKey& Named : NamedKeys)
	{
		if (Name == Named.Name)
		{
			return Named.Key;
		}
	}
	return FKey();
}

std::string FKey::GetName() const
{
	if (Kind == EKind::Keyboard)
	{
		return LexToString(Key);
	}
	for (const FNamedKey& Named : NamedKeys)
	{
		if (Named.Key == *this)
		{
			return Named.Name;
		}
	}
	return "None";
}

std::vector<FKey> FKey::GetAll()
{
	std::vector<FKey> Keys;
	for (size_t Index = static_cast<size_t>(EKey::Unknown) + 1; Index < static_cast<size_t>(EKey::Count); ++Index)
	{
		Keys.push_back(static_cast<EKey>(Index));
	}
	for (const FNamedKey& Named : NamedKeys)
	{
		Keys.push_back(Named.Key);
	}
	return Keys;
}

bool FKey::IsDown(const FInputState& Input) const
{
	switch (Kind)
	{
		case EKind::Keyboard:
			return Input.IsKeyDown(Key);
		case EKind::MouseButton:
			return Input.IsMouseButtonDown(Button);
		case EKind::GamepadButton:
			return Input.IsGamepadButtonDown(GamepadButton);
		default:
			return false;
	}
}

bool FKey::WasPressed(const FInputState& Input) const
{
	switch (Kind)
	{
		case EKind::Keyboard:
			return Input.WasKeyPressed(Key);
		case EKind::MouseButton:
			return Input.WasMouseButtonPressed(Button);
		case EKind::GamepadButton:
			return Input.WasGamepadButtonPressed(GamepadButton);
		default:
			return false;
	}
}

bool FKey::WasReleased(const FInputState& Input) const
{
	switch (Kind)
	{
		case EKind::Keyboard:
			return Input.WasKeyReleased(Key);
		case EKind::MouseButton:
			return Input.WasMouseButtonReleased(Button);
		case EKind::GamepadButton:
			return Input.WasGamepadButtonReleased(GamepadButton);
		default:
			return false;
	}
}

float FKey::GetValue(const FInputState& Input) const
{
	switch (Kind)
	{
		case EKind::MouseX:
			return static_cast<float>(Input.GetCursorDelta().x);
		case EKind::MouseY:
			// The window's y grows downwards.
			return static_cast<float>(-Input.GetCursorDelta().y);
		case EKind::MouseWheel:
			return static_cast<float>(Input.GetScroll().y);
		case EKind::GamepadAxis:
			return Input.GetGamepadAxis(GamepadAxis);
		default:
			return IsDown(Input) ? 1.0f : 0.0f;
	}
}

// ---- FPlayerInput ----

void FPlayerInput::AddMappings(const FProjectInput& Mappings, std::vector<std::string>& OutWarnings)
{
	const auto Read = [&OutWarnings](const std::string& Name, const std::string& Mapping) -> FKey
	{
		const FKey Key = FKey::FromName(Name);
		if (!Key.IsValid() && Name != Key.GetName())
		{
			OutWarnings.push_back("The input " + Mapping + " has a key called '" + Name + "', and there is none");
		}
		return Key;
	};
	for (const FInputActionKey& Action : Mappings.Actions)
	{
		if (const FKey Key = Read(Action.Key, Action.Name); Key.IsValid())
		{
			AddActionMapping(Action.Name, Key);
		}
	}
	for (const FInputAxisKey& Axis : Mappings.Axes)
	{
		if (const FKey Key = Read(Axis.Key, Axis.Name); Key.IsValid())
		{
			AddAxisMapping(Axis.Name, Key, Axis.Scale);
		}
	}
}

void FPlayerInput::AddActionMapping(std::string_view Action, FKey Key)
{
	const bool bKnown = std::any_of(Actions.begin(),
									Actions.end(),
									[Action, &Key](const FActionMapping& Mapping)
									{ return Mapping.Action == Action && Mapping.Key == Key; });
	if (!bKnown && Key.IsValid())
	{
		Actions.push_back({std::string(Action), Key});
	}
}

void FPlayerInput::AddAxisMapping(std::string_view Axis, FKey Key, float Scale)
{
	if (Key.IsValid())
	{
		Axes.push_back({std::string(Axis), Key, Scale});
	}
}

bool FPlayerInput::HasAction(std::string_view Action) const
{
	return std::any_of(
		Actions.begin(), Actions.end(), [Action](const FActionMapping& Mapping) { return Mapping.Action == Action; });
}

bool FPlayerInput::HasAxis(std::string_view Axis) const
{
	return std::any_of(Axes.begin(), Axes.end(), [Axis](const FAxisMapping& Mapping) { return Mapping.Axis == Axis; });
}

bool FPlayerInput::WasActionPressed(const FInputState& Input, std::string_view Action) const
{
	return std::any_of(Actions.begin(),
					   Actions.end(),
					   [&Input, Action](const FActionMapping& Mapping)
					   { return Mapping.Action == Action && Mapping.Key.WasPressed(Input); });
}

bool FPlayerInput::WasActionReleased(const FInputState& Input, std::string_view Action) const
{
	return std::any_of(Actions.begin(),
					   Actions.end(),
					   [&Input, Action](const FActionMapping& Mapping)
					   { return Mapping.Action == Action && Mapping.Key.WasReleased(Input); });
}

bool FPlayerInput::IsActionDown(const FInputState& Input, std::string_view Action) const
{
	return std::any_of(Actions.begin(),
					   Actions.end(),
					   [&Input, Action](const FActionMapping& Mapping)
					   { return Mapping.Action == Action && Mapping.Key.IsDown(Input); });
}

float FPlayerInput::GetAxisValue(const FInputState& Input, std::string_view Axis) const
{
	float Value = 0.0f;
	for (const FAxisMapping& Mapping : Axes)
	{
		if (Mapping.Axis == Axis)
		{
			Value += Mapping.Key.GetValue(Input) * Mapping.Scale;
		}
	}
	return Value;
}
