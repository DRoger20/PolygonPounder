#pragma once

#include "Gameplay/Controller.h"
#include "Gameplay/PlayerInput.h"

#include "Gameplay/PlayerController.generated.h"

class UInputComponent;

/**
 * The player's controller, after Unreal's: it passes keyboard, mouse and gamepad to its pawn's input bindings and its
 * own, turns where it looks with the mouse (AddYawInput and its sisters), and shows the game through the camera of its
 * view target, which is its pawn once it possesses one. The game mode makes it when the game starts.
 */
UCLASS()
class APlayerController : public AController
{
	GENERATED_BODY()

public:
	APlayerController();

	/** Degrees the control rotation turns per unit of AddYawInput, AddPitchInput and AddRollInput. */
	UPROPERTY(EditAnywhere)
	float InputYawScale = 1.0f;
	UPROPERTY(EditAnywhere)
	float InputPitchScale = 1.0f;
	UPROPERTY(EditAnywhere)
	float InputRollScale = 1.0f;

	/**
	 * Shows the mouse cursor, for games played with it, such as one with menus. Otherwise, as in Unreal, the game
	 * captures the mouse: the cursor is hidden and held in the window, so the mouse turns the view without end. (In the
	 * editor, Shift+F1 frees it and a click in the viewport captures it again.)
	 */
	UPROPERTY(EditAnywhere)
	bool bShowMouseCursor = false;

	/** Bind the controller's own input here, such as a pause menu's key. Called once, in its first frame. */
	virtual void SetupInputComponent() {}
	UInputComponent* GetInputComponent() const { return InputComponent; }

	/**
	 * Turns the control rotation once input is processed in this frame, as Unreal's do: positive yaw turns right,
	 * positive pitch looks down, positive roll rolls clockwise. Pitch stays between looking straight down and up.
	 */
	UFUNCTION(BlueprintCallable)
	void AddYawInput(float Value) { RotationInput.Yaw += Value; }
	UFUNCTION(BlueprintCallable)
	void AddPitchInput(float Value) { RotationInput.Pitch += Value; }
	UFUNCTION(BlueprintCallable)
	void AddRollInput(float Value) { RotationInput.Roll += Value; }

	bool IsInputKeyDown(FKey Key) const;
	bool WasInputKeyJustPressed(FKey Key) const;
	bool WasInputKeyJustReleased(FKey Key) const;
	/** What a key gives this frame: 1 or 0, how far the mouse moved, or where a stick is (see FKey::GetValue). */
	float GetInputKeyValue(FKey Key) const;
	UFUNCTION(BlueprintPure)
	bool IsGamepadConnected() const;
	/** Whether the player used the gamepad last, rather than keyboard and mouse: which buttons to tell them to press.
	 */
	UFUNCTION(BlueprintPure)
	bool IsUsingGamepad() const;

	/**
	 * Shows the game through an actor's camera: the first entity with a Camera component at the actor or below it,
	 * found again each frame. Null, or an actor without one, shows the scene's first camera.
	 */
	UFUNCTION(BlueprintCallable)
	void SetViewTarget(AActor* NewViewTarget) { ViewTarget = NewViewTarget; }
	UFUNCTION(BlueprintPure)
	AActor* GetViewTarget() const { return ViewTarget; }

	bool IsLocalPlayerController() const override { return true; }

	/**
	 * For the world, every frame before the actors tick: passes input to the pawn's input component and then its own,
	 * turns the control rotation and the pawn, and points the scene's camera. Sets up its input the first time. While
	 * the game is paused, only the bindings with bExecuteWhenPaused are called, and nothing turns.
	 */
	void TickPlayerInput(bool bGamePaused = false);

private:
	/** The entity with the camera to look through, or none. */
	FEntity FindViewCamera() const;

	UPROPERTY()
	UInputComponent* InputComponent = nullptr;
	UPROPERTY()
	AActor* ViewTarget = nullptr;
	/** What AddYawInput and its sisters asked for in this frame, in their units. */
	FRotator RotationInput;
	bool bInputSetUp = false;
};
