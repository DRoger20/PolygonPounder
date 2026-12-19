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

/** A function that is called with an axis's value every frame. */
struct FInputAxisBinding
{
	std::string Axis;
	std::function<void(float)> Function;
	/** Calls it while the game is paused too (UWorld::SetGamePaused). */
	bool bExecuteWhenPaused = false;
	/** The value it was last called with. */
	float Value = 0.0f;
};

/** A function that is called as a key goes down or up: one of an action's keys, or a key itself. */
struct FInputActionBinding
{
	/** Empty for a key. */
	std::string Action;
	FKey Key;
	EInputEvent Event = IE_Pressed;
	std::function<void()> Function;
	/** Calls it while the game is paused too (UWorld::SetGamePaused), as the key that closes a pause menu needs. */
	bool bExecuteWhenPaused = false;

private:
	friend class UInputComponent;

	/** The key went down in a frame that was skipped, so its release is nobody's business. */
	bool bPressSkipped = false;
	/** The key came up in a frame that was skipped: whoever heard of the press still has to hear of it. */
	bool bOwesRelease = false;
};

/**
 * Connects input to functions, after Unreal's: the actions and axes the project names (FPlayerInput), and keys. A
 * player controller has one, and gives its pawn one to fill in APawn::SetupPlayerInputComponent:
 *
 *     PlayerInputComponent->BindAxis("MoveForward", this, &AMyPawn::MoveForward);
 *     PlayerInputComponent->BindAction("Jump", IE_Pressed, this, &ACharacter::Jump);
 *     InputComponent->BindKey(EKey::Escape, IE_Pressed, this, &AMyController::TogglePause).bExecuteWhenPaused = true;
 *
 * What the functions that bind return can be changed until the next one is called.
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
	FInputAxisBinding& BindAxis(std::string_view AxisName, T* Object, std::type_identity_t<void (T::*)(float)> Function)
	{
		return BindAxis(AxisName, [Object, Function](float Value) { (Object->*Function)(Value); });
	}
	FInputAxisBinding& BindAxis(std::string_view AxisName, std::function<void(float)> Function);

	/** Calls Function in the frame one of the action's keys goes down (IE_Pressed) or up (IE_Released). */
	template <typename T>
	FInputActionBinding&
	BindAction(std::string_view ActionName, EInputEvent Event, T* Object, std::type_identity_t<void (T::*)()> Function)
	{
		return BindAction(ActionName, Event, [Object, Function]() { (Object->*Function)(); });
	}
	FInputActionBinding& BindAction(std::string_view ActionName, EInputEvent Event, std::function<void()> Function);

	/** The same for one key, whatever the project's mappings say. */
	template <typename T>
	FInputActionBinding& BindKey(FKey Key, EInputEvent Event, T* Object, std::type_identity_t<void (T::*)()> Function)
	{
		return BindKey(Key, Event, [Object, Function]() { (Object->*Function)(); });
	}
	FInputActionBinding& BindKey(FKey Key, EInputEvent Event, std::function<void()> Function);

	/** The value a bound axis had when input was last processed, or 0. */
	float GetAxisValue(std::string_view AxisName) const;

	bool HasBindings() const { return !Actions.empty() || !Axes.empty(); }
	void ClearActionBindings();
	void ClearAxisBindings();
	/** Removes every binding. */
	void ClearBindings();

	/**
	 * Calls what is bound: actions and keys that went down or up in this frame, then every axis with its value. While
	 * the game is paused, the bindings without bExecuteWhenPaused skip it.
	 */
	void ProcessInput(const FInputState& Input, const FPlayerInput& Mappings, bool bGamePaused = false);

	/**
	 * A frame whose input is not for the bindings. The release of a key that was held before is not lost: it is called
	 * once input is processed again, so that nobody goes on firing.
	 */
	void SkipInput(const FInputState& Input, const FPlayerInput& Mappings);

private:
	/** Notes a frame of input, skipped or not, and says whether to call the binding's function for it. */
	static bool
	Advance(FInputActionBinding& Binding, const FInputState& Input, const FPlayerInput& Mappings, bool bSkipped);

	/** Those of actions and those of keys, in the order they were bound. */
	std::vector<FInputActionBinding> Actions;
	std::vector<FInputAxisBinding> Axes;
};
