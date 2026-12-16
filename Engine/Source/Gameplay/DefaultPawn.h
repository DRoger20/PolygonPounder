#pragma once

#include "Gameplay/Pawn.h"

#include "Gameplay/DefaultPawn.generated.h"

/**
 * A pawn that flies where it looks, after Unreal's: the game mode's pawn unless it names another. It moves with W, A,
 * S and D or the arrow keys, rises with E or Space and sinks with Q or C, and looks around with the mouse, through the
 * DefaultPawn_ input names it adds if the project has none of them. Without a camera below it, it becomes one.
 */
UCLASS()
class ADefaultPawn : public APawn
{
	GENERATED_BODY()

public:
	ADefaultPawn();

	/** Metres per second. */
	UPROPERTY(EditAnywhere)
	float MaxSpeed = 8.0f;

	void BeginPlay() override;
	void Tick(float DeltaSeconds) override;
	void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	void MoveForward(float Value);
	void MoveRight(float Value);
	void MoveUp(float Value);
	void Turn(float Value);
	void LookUp(float Value);
};
