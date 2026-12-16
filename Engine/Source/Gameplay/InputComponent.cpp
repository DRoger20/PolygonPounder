#include "Gameplay/InputComponent.h"

#include <utility>

UInputComponent::UInputComponent()
{
	// Its owner's controller calls it, when input is processed.
	PrimaryComponentTick.bCanEverTick = false;
}

void UInputComponent::BindAxis(std::string_view AxisName, std::function<void(float)> Function)
{
	Axes.push_back({std::string(AxisName), std::move(Function), 0.0f});
}

void UInputComponent::BindAction(std::string_view ActionName, EInputEvent Event, std::function<void()> Function)
{
	Actions.push_back({std::string(ActionName), Event, std::move(Function)});
}

void UInputComponent::BindKey(FKey Key, EInputEvent Event, std::function<void()> Function)
{
	Keys.push_back({Key, Event, std::move(Function)});
}

float UInputComponent::GetAxisValue(std::string_view AxisName) const
{
	for (const FAxisBinding& Binding : Axes)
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
	Keys.clear();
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

void UInputComponent::ProcessInput(const FInputState& Input, const FPlayerInput& Mappings)
{
	// What to call is decided first: the functions may bind, unbind or destroy things.
	std::vector<std::function<void()>> Calls;
	for (const FActionBinding& Binding : Actions)
	{
		const bool bHappened = Binding.Event == IE_Pressed ? Mappings.WasActionPressed(Input, Binding.Action)
														   : Mappings.WasActionReleased(Input, Binding.Action);
		if (bHappened)
		{
			Calls.push_back(Binding.Function);
		}
	}
	for (const FKeyBinding& Binding : Keys)
	{
		if (Binding.Event == IE_Pressed ? Binding.Key.WasPressed(Input) : Binding.Key.WasReleased(Input))
		{
			Calls.push_back(Binding.Function);
		}
	}
	std::vector<std::pair<std::function<void(float)>, float>> AxisCalls;
	for (FAxisBinding& Binding : Axes)
	{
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
