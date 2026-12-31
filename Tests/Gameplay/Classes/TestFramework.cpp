#include "TestFramework.h"

#include "Gameplay/CharacterMovementComponent.h"
#include "TestActors.h"

void ATestPawn::BeginPlay()
{
	Super::BeginPlay();
	RecordGameplayEvent(*this, "BeginPlay");
}

void ATestPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	RecordGameplayEvent(*this, "SetupPlayerInputComponent");
	PlayerInputComponent->BindAxis("MoveForward", this, &ATestPawn::MoveForward);
	PlayerInputComponent->BindAxis("Turn", this, &APawn::AddControllerYawInput);
	PlayerInputComponent->BindAxis("LookUp", this, &APawn::AddControllerPitchInput);
	PlayerInputComponent->BindAction("Fire", IE_Pressed, this, &ATestPawn::Fire);
	PlayerInputComponent->BindAction("Fire", IE_Released, this, &ATestPawn::StopFire);
}

void ATestPawn::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	RecordGameplayEvent(*this, "PossessedBy " + NewController->GetName());
}

void ATestPawn::UnPossessed()
{
	Super::UnPossessed();
	RecordGameplayEvent(*this, "UnPossessed");
}

void ATestPawn::MoveForward(float Value)
{
	LastForward = Value;
	AddMovementInput(GetActorForwardVector(), Value);
}

ATestGameMode::ATestGameMode()
{
	DefaultPawnClass = ATestPawn::StaticClass();
}

void ATestGameMode::BeginPlay()
{
	Super::BeginPlay();
	RecordGameplayEvent(*this, "BeginPlay");
}

void ATestCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	PlayerInputComponent->BindAxis("MoveForward", this, &ATestCharacter::MoveForward);
	PlayerInputComponent->BindAction("Jump", IE_Pressed, this, &ACharacter::Jump);
}

void ATestCharacter::MoveForward(float Value)
{
	AddMovementInput(GetActorForwardVector(), Value);
}

void ATestAIController::OnMoveCompleted(EPathFollowingResult Result)
{
	Results.push_back(Result);
	if (!Places.empty())
	{
		const FVector Next = Places.back();
		Places.pop_back();
		MoveToLocation(Next);
	}
}
