#pragma once

#include "Gameplay/ActorComponent.h"
#include "Gameplay/PlayerInput.h"

#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Gameplay/InputComponent.generated.h"

/** When an action's function is called: as one of its keys goes down, or up. */
enum EInputEvent : uint8
{
	IE_Pressed,
	IE_Released,
};

/**
 * Connects input to functions, after Unreal's: the actions and axes the project names (FPlayerInput), and keys. A
 * player controller has one, and gives its pawn one to fill in APawn::SetupPlayerInputComponent:
 *
 *     PlayerInputComponent->BindAxis("MoveForward", this, &AMyPawn::MoveForward);
 *     PlayerInputComponent->BindAction("Jump", IE_Pressed, this, &ACharacter::Jump);
 *
 * The objects whose functions are bound must outlive the bindings, as an actor's own functions do.
 */
UCLASS(NotPlaceable)
class UInputComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UInputComponent();

	/** Calls Function with the axis's value every frame, 0 included. */
	template <typename T>
	void BindAxis(std::string_view AxisName, T* Object, std::type_identity_t<void (T::*)(float)> Function)
	{
		BindAxis(AxisName, [Object, Function](float Value) { (Object->*Function)(Value); });
	}
	void BindAxis(std::string_view AxisName, std::function<void(float)> Function);

	/** Calls Function in the frame one of the action's keys goes down (IE_Pressed) or up (IE_Released). */
	template <typename T>
	void
	BindAction(std::string_view ActionName, EInputEvent Event, T* Object, std::type_identity_t<void (T::*)()> Function)
	{
		BindAction(ActionName, Event, [Object, Function]() { (Object->*Function)(); });
	}
	void BindAction(std::string_view ActionName, EInputEvent Event, std::function<void()> Function);

	/** The same for one key, whatever the project's mappings say. */
	template <typename T>
	void BindKey(FKey Key, EInputEvent Event, T* Object, std::type_identity_t<void (T::*)()> Function)
	{
		BindKey(Key, Event, [Object, Function]() { (Object->*Function)(); });
	}
	void BindKey(FKey Key, EInputEvent Event, std::function<void()> Function);

	/** The value a bound axis had when input was last processed, or 0. */
	float GetAxisValue(std::string_view AxisName) const;

	bool HasBindings() const { return !Actions.empty() || !Axes.empty() || !Keys.empty(); }
	void ClearActionBindings();
	void ClearAxisBindings();
	/** Removes every binding. */
	void ClearBindings();

	/** Calls what is bound: actions and keys that went down or up in this frame, then every axis with its value. */
	void ProcessInput(const FInputState& Input, const FPlayerInput& Mappings);

private:
	struct FActionBinding
	{
		std::string Action;
		EInputEvent Event = IE_Pressed;
		std::function<void()> Function;
	};

	struct FKeyBinding
	{
		FKey Key;
		EInputEvent Event = IE_Pressed;
		std::function<void()> Function;
	};

	struct FAxisBinding
	{
		std::string Axis;
		std::function<void(float)> Function;
		float Value = 0.0f;
	};

	std::vector<FActionBinding> Actions;
	std::vector<FKeyBinding> Keys;
	std::vector<FAxisBinding> Axes;
};
