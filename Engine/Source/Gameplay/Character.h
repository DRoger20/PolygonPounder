#pragma once

#include "Gameplay/Pawn.h"

#include "Gameplay/Character.generated.h"

class UCharacterMovementComponent;

/**
 * A pawn that walks, jumps and falls, after Unreal's: its CharacterMovement component moves it with the engine's
 * character physics (FCharacterComponent), in the direction of its movement input.
 */
UCLASS()
class ACharacter : public APawn
{
	GENERATED_BODY()

public:
	ACharacter();

	UCharacterMovementComponent* GetCharacterMovement() const { return CharacterMovement; }

	/** Jumps in this frame, if it stands on the ground. Bind it to an action: BindAction("Jump", IE_Pressed, ...). */
	UFUNCTION(BlueprintCallable)
	virtual void Jump() { bPressedJump = true; }
	/** Forgets a jump that has not happened yet. */
	UFUNCTION(BlueprintCallable)
	virtual void StopJumping() { bPressedJump = false; }
	/** It stands on the ground. */
	UFUNCTION(BlueprintPure)
	bool CanJump() const;

	/** A jump is asked for, which happens when the movement component next ticks. */
	bool bPressedJump = false;

private:
	UPROPERTY()
	UCharacterMovementComponent* CharacterMovement = nullptr;
};
