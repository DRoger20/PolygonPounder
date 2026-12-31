#pragma once

#include "Gameplay/AIController.h"
#include "Gameplay/Character.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/InputComponent.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/PlayerController.h"

#include "TestFramework.generated.h"

/** A pawn that writes down what its controller does to it, and turns and moves with the input mappings. */
UCLASS()
class ATestPawn : public APawn
{
	GENERATED_BODY()

public:
	void BeginPlay() override;
	void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	void PossessedBy(AController* NewController) override;
	void UnPossessed() override;

	void MoveForward(float Value);
	void Fire() { ++NumFired; }
	void StopFire() { ++NumStopped; }

	int32 NumFired = 0;
	int32 NumStopped = 0;
	float LastForward = 0.0f;
};

/** Rules that give the player a test pawn, and write down when they begin. */
UCLASS()
class ATestGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ATestGameMode();

	void BeginPlay() override;
};

/** Lives two seconds once it begins to play. */
UCLASS()
class ATestProjectile : public AActor
{
	GENERATED_BODY()

public:
	ATestProjectile() { InitialLifeSpan = 2.0f; }
};

/** Writes down how its moves end, and goes to the places of its list one after the other. */
UCLASS()
class ATestAIController : public AAIController
{
	GENERATED_BODY()

public:
	void OnMoveCompleted(EPathFollowingResult Result) override;

	std::vector<EPathFollowingResult> Results;
	/** Where to go next, the last one first. */
	std::vector<FVector> Places;
};

/** A character that walks with MoveForward and jumps with the Jump action. */
UCLASS()
class ATestCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	void MoveForward(float Value);
};
