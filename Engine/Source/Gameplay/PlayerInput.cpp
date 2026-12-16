#include "Gameplay/PlayerInput.h"

#include "Core/Project.h"

#include <algorithm>

namespace
{
struct FMouseName
{
	const char* Name;
	EMouseButton Button;
};

constexpr FMouseName MouseButtonNames[] = {
	{"LeftMouseButton", EMouseButton::Left},
	{"RightMouseButton", EMouseButton::Right},
	{"MiddleMouseButton", EMouseButton::Middle},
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
	for (const FMouseName& Mouse : MouseButtonNames)
	{
		if (Name == Mouse.Name)
		{
			return FKey(Mouse.Button);
		}
	}
	if (Name == "MouseX")
	{
		return MouseX();
	}
	if (Name == "MouseY")
	{
		return MouseY();
	}
	if (Name == "MouseWheelAxis")
	{
		return MouseWheelAxis();
	}
	return FKey();
}

std::string FKey::GetName() const
{
	switch (Kind)
	{
		case EKind::Keyboard:
			return LexToString(Key);
		case EKind::MouseButton:
			for (const FMouseName& Mouse : MouseButtonNames)
			{
				if (Mouse.Button == Button)
				{
					return Mouse.Name;
				}
			}
			break;
		case EKind::MouseX:
			return "MouseX";
		case EKind::MouseY:
			return "MouseY";
		case EKind::MouseWheel:
			return "MouseWheelAxis";
		case EKind::None:
			break;
	}
	return "None";
}

bool FKey::IsDown(const FInputState& Input) const
{
	return Kind == EKind::Keyboard ? Input.IsKeyDown(Key)
								   : Kind == EKind::MouseButton && Input.IsMouseButtonDown(Button);
}

bool FKey::WasPressed(const FInputState& Input) const
{
	return Kind == EKind::Keyboard ? Input.WasKeyPressed(Key)
								   : Kind == EKind::MouseButton && Input.WasMouseButtonPressed(Button);
}

bool FKey::WasReleased(const FInputState& Input) const
{
	return Kind == EKind::Keyboard ? Input.WasKeyReleased(Key)
								   : Kind == EKind::MouseButton && Input.WasMouseButtonReleased(Button);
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
		if (!Key.IsValid())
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
