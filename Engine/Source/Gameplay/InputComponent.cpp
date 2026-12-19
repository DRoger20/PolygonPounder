#include "Gameplay/InputComponent.h"

#include <utility>

UInputComponent::UInputComponent()
{
	// Its owner's controller calls it, when input is processed.
	PrimaryComponentTick.bCanEverTick = false;
}

FInputAxisBinding& UInputComponent::BindAxis(std::string_view AxisName, std::function<void(float)> Function)
{
	FInputAxisBinding& Binding = Axes.emplace_back();
	Binding.Axis = AxisName;
	Binding.Function = std::move(Function);
	return Binding;
}

FInputActionBinding&
UInputComponent::BindAction(std::string_view ActionName, EInputEvent Event, std::function<void()> Function)
{
	FInputActionBinding& Binding = Actions.emplace_back();
	Binding.Action = ActionName;
	Binding.Event = Event;
	Binding.Function = std::move(Function);
	return Binding;
}

FInputActionBinding& UInputComponent::BindKey(FKey Key, EInputEvent Event, std::function<void()> Function)
{
	FInputActionBinding& Binding = BindAction({}, Event, std::move(Function));
	Binding.Key = Key;
	return Binding;
}

float UInputComponent::GetAxisValue(std::string_view AxisName) const
{
	for (const FInputAxisBinding& Binding : Axes)
	{
		if (Binding.Axis == AxisName)
		{
			return Binding.Value;
		}
	}
	return 0.0f;
}

void UInputComponent::ClearActionBindings()
{
	Actions.clear();
}

void UInputComponent::ClearAxisBindings()
{
	Axes.clear();
}

void UInputComponent::ClearBindings()
{
	ClearActionBindings();
	ClearAxisBindings();
}

bool UInputComponent::Advance(FInputActionBinding& Binding,
							  const FInputState& Input,
							  const FPlayerInput& Mappings,
							  bool bSkipped)
{
	const bool bIsKey = Binding.Action.empty();
	const bool bPressed = bIsKey ? Binding.Key.WasPressed(Input) : Mappings.WasActionPressed(Input, Binding.Action);
	const bool bReleased = bIsKey ? Binding.Key.WasReleased(Input) : Mappings.WasActionReleased(Input, Binding.Action);
	if (bSkipped)
	{
		Binding.bPressSkipped |= bPressed;
		if (bReleased)
		{
			Binding.bOwesRelease |= !Binding.bPressSkipped;
			Binding.bPressSkipped = false;
		}
		return false;
	}
	const bool bOwedRelease = std::exchange(Binding.bOwesRelease, false);
	Binding.bPressSkipped = false;
	return Binding.Event == IE_Pressed ? bPressed : bReleased || bOwedRelease;
}

void UInputComponent::ProcessInput(const FInputState& Input, const FPlayerInput& Mappings, bool bGamePaused)
{
	// What to call is decided first: the functions may bind, unbind or destroy things.
	std::vector<std::function<void()>> Calls;
	for (FInputActionBinding& Binding : Actions)
	{
		if (Advance(Binding, Input, Mappings, bGamePaused && !Binding.bExecuteWhenPaused))
		{
			Calls.push_back(Binding.Function);
		}
	}
	std::vector<std::pair<std::function<void(float)>, float>> AxisCalls;
	for (FInputAxisBinding& Binding : Axes)
	{
		if (bGamePaused && !Binding.bExecuteWhenPaused)
		{
			Binding.Value = 0.0f;
			continue;
		}
		Binding.Value = Mappings.GetAxisValue(Input, Binding.Axis);
		AxisCalls.emplace_back(Binding.Function, Binding.Value);
	}
	for (const std::function<void()>& Call : Calls)
	{
		Call();
	}
	for (const auto& [Call, Value] : AxisCalls)
	{
		Call(Value);
	}
}

void UInputComponent::SkipInput(const FInputState& Input, const FPlayerInput& Mappings)
{
	for (FInputActionBinding& Binding : Actions)
	{
		Advance(Binding, Input, Mappings, true);
	}
	for (FInputAxisBinding& Binding : Axes)
	{
		Binding.Value = 0.0f;
	}
}
