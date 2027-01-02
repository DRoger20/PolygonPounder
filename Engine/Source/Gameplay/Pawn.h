#pragma once

#include "Gameplay/Actor.h"

#include "Gameplay/Pawn.generated.h"

class AController;
class APlayerController;
class UInputComponent;

/**
 * An actor that a controller moves, after Unreal's: the player's controller once it possesses it. Movement input added
 * to it waits for what moves the pawn to use it, such as ACharacter's movement component; a plain pawn has nothing that
 * does.
 */
UCLASS()
class APawn : public AActor
{
	GENERATED_BODY()

public:
	/** The game mode gives it to the player when the game starts, rather than a pawn of its own (DefaultPawnClass). */
	UPROPERTY(EditAnywhere)
	bool bAutoPossessPlayer = false;

	/**
	 * What controls it unless the player does: a class of controllers, usually one deriving from AAIController. Each
	 * pawn gets one of its own when it begins to play, which goes with it. None for a pawn that does nothing by itself.
	 */
	UPROPERTY(EditAnywhere)
	TSubclassOf<AController> AIControllerClass;

	/** It turns with its controller: the control rotation's yaw. */
	UPROPERTY(EditAnywhere)
	bool bUseControllerRotationYaw = true;
	/** It looks up and down with its controller. */
	UPROPERTY(EditAnywhere)
	bool bUseControllerRotationPitch = false;
	UPROPERTY(EditAnywhere)
	bool bUseControllerRotationRoll = false;

	/**
	 * A camera below it (an entity with a Camera component that its controller looks through) looks where the
	 * controller looks, as a head does: it takes the control rotation in the world. Not one on a spring arm
	 * (USpringArmComponent), which turns with the arm.
	 */
	UPROPERTY(EditAnywhere)
	bool bCameraUsesControlRotation = true;

	/** A player controller possessed it: bind its input here. Called at each possession, with no bindings left. */
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) { (void)PlayerInputComponent; }
	/** A controller took control of it. */
	virtual void PossessedBy(AController* NewController) { (void)NewController; }
	/** Its controller let go of it. */
	virtual void UnPossessed() {}

	/** A controller took control of it: PossessedBy for Blueprints, and after it. */
	UFUNCTION(BlueprintImplementableEvent)
	void ReceivePossessed(AController* NewController);
	/** Its controller let go of it: UnPossessed for Blueprints, and after it. */
	UFUNCTION(BlueprintImplementableEvent)
	void ReceiveUnPossessed();

	/** Gives it a controller of its AIControllerClass, such as after the player left it. Nothing if it has one. */
	UFUNCTION(BlueprintCallable)
	void SpawnDefaultController();

	UFUNCTION(BlueprintPure)
	AController* GetController() const { return Controller; }
	template <typename T>
	T* GetController() const
	{
		return Cast<T>(Controller);
	}
	UFUNCTION(BlueprintPure)
	bool IsPlayerControlled() const;
	/** What the player's input is bound to, while a player controller possesses it. */
	UInputComponent* GetInputComponent() const { return InputComponent; }

	/**
	 * Keeps its controller's input from its bindings until EnableInput, such as while a menu is open. The controller's
	 * own bindings go on, so a key bound there can close the menu. Null stands for its controller; another one's input
	 * does not reach it anyway.
	 */
	UFUNCTION(BlueprintCallable)
	void DisableInput(const APlayerController* PlayerController);
	UFUNCTION(BlueprintCallable)
	void EnableInput(const APlayerController* PlayerController);
	UFUNCTION(BlueprintPure)
	bool InputEnabled() const { return bInputEnabled; }

	/** Asks to move in a direction of the world, Scale times. What moves the pawn adds up a frame's input. */
	UFUNCTION(BlueprintCallable)
	void AddMovementInput(const FVector& WorldDirection, float ScaleValue = 1.0f);
	FVector GetPendingMovementInputVector() const { return PendingMovementInput; }
	/** For what moves the pawn: the frame's movement input, which starts over at 0. */
	FVector ConsumeMovementInputVector();
	/** What ConsumeMovementInputVector returned last. */
	UFUNCTION(BlueprintPure)
	FVector GetLastMovementInputVector() const { return LastMovementInput; }

	/**
	 * Turns the player controller's control rotation, as Unreal's do: positive yaw turns right, positive pitch looks
	 * down (so bind the mouse's Y with a negative scale), positive roll rolls clockwise. Nothing without one.
	 */
	UFUNCTION(BlueprintCallable)
	void AddControllerYawInput(float Value);
	UFUNCTION(BlueprintCallable)
	void AddControllerPitchInput(float Value);
	UFUNCTION(BlueprintCallable)
	void AddControllerRollInput(float Value);
	/**
	 * The same for as long as something is held, such as a gamepad's stick, in degrees per second: bind an axis that
	 * the stick moves with its fastest turn as the scale. Up is positive on a stick too, so pitch takes a negative one.
	 */
	UFUNCTION(BlueprintCallable)
	void AddControllerYawRate(float DegreesPerSecond);
	UFUNCTION(BlueprintCallable)
	void AddControllerPitchRate(float DegreesPerSecond);
	/** Where its controller looks; its own rotation without one. */
	UFUNCTION(BlueprintPure)
	FRotator GetControlRotation() const;

	/** Turns the pawn with its controller, as bUseControllerRotationYaw and its sisters say. Called every frame. */
	virtual void FaceRotation(const FRotator& NewControlRotation);

private:
	friend class AController;

	UPROPERTY()
	AController* Controller = nullptr;
	UPROPERTY()
	UInputComponent* InputComponent = nullptr;
	bool bInputEnabled = true;
	FVector PendingMovementInput{0.0f};
	FVector LastMovementInput{0.0f};
};
