#pragma once

#include "Gameplay/ActorComponent.h"
#include "Gameplay/GameTypes.h"

#include "Gameplay/CharacterMovementComponent.generated.h"

/**
 * Walks, jumps and falls a character (ACharacter, or any pawn it is part of), after Unreal's: every frame it turns the
 * pawn's movement input into the walking velocity of the entity's Character component, which physics moves around
 * obstacles. When the game starts it gives the entity a Character component and a collider (a capsule 1.8 m tall, the
 * entity's origin at its feet) unless it has them.
 */
UCLASS()
class UCharacterMovementComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** Metres per second it walks at, with input of full strength. */
	UPROPERTY(EditAnywhere)
	float MaxWalkSpeed = 6.0f;
	/** Metres per second upwards that a jump starts with. */
	UPROPERTY(EditAnywhere)
	float JumpZVelocity = 5.0f;
	/** It turns to face where it walks, rather than with its controller (turn APawn::bUseControllerRotationYaw off). */
	UPROPERTY(EditAnywhere)
	bool bOrientRotationToMovement = false;
	/** Degrees per second it turns at when bOrientRotationToMovement. */
	UPROPERTY(EditAnywhere)
	float RotationRate = 540.0f;

	void BeginPlay() override;
	void TickComponent(float DeltaSeconds) override;

	/** It stands on ground that is not too steep. */
	UFUNCTION(BlueprintPure)
	bool IsMovingOnGround() const;
	UFUNCTION(BlueprintPure)
	bool IsFalling() const { return !IsMovingOnGround(); }
	/** Metres per second, as physics last moved it. */
	UFUNCTION(BlueprintPure)
	FVector GetVelocity() const;
	/** Starts a jump if it stands on the ground; false if it does not. */
	UFUNCTION(BlueprintCallable)
	bool DoJump();
};
