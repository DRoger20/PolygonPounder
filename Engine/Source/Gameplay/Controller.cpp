#include "Gameplay/Controller.h"

#include "Gameplay/InputComponent.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/PlayerController.h"

void AController::Possess(APawn* InPawn)
{
	if (!IsValid(InPawn) || InPawn == Pawn || IsPendingKill())
	{
		return;
	}
	UnPossess();
	if (AController* OldController = InPawn->Controller)
	{
		OldController->LosePawn();
	}
	Pawn = InPawn;
	InPawn->Controller = this;
	const FRotator Rotation = InPawn->GetActorRotation();
	ControlRotation = FRotator(Rotation.Pitch, Rotation.Yaw, 0.0f);
	if (APlayerController* Player = Cast<APlayerController>(this))
	{
		// The player's input goes to the pawn from now on, bound afresh.
		if (InPawn->InputComponent == nullptr)
		{
			InPawn->InputComponent = InPawn->AddComponentByClass<UInputComponent>();
		}
		if (InPawn->InputComponent != nullptr)
		{
			InPawn->InputComponent->ClearBindings();
			InPawn->SetupPlayerInputComponent(InPawn->InputComponent);
		}
		Player->SetViewTarget(InPawn);
	}
	InPawn->PossessedBy(this);
	InPawn->ReceivePossessed(this);
	OnPossess(InPawn);
	ReceivePossess(InPawn);
}

void AController::LosePawn()
{
	UnPossess();
	if (bMadeForPawn)
	{
		Destroy();
	}
}

void AController::UnPossess()
{
	APawn* OldPawn = Pawn;
	if (OldPawn == nullptr)
	{
		return;
	}
	Pawn = nullptr;
	OldPawn->Controller = nullptr;
	if (OldPawn->InputComponent != nullptr)
	{
		OldPawn->InputComponent->ClearBindings();
	}
	if (APlayerController* Player = Cast<APlayerController>(this);
		Player != nullptr && Player->GetViewTarget() == OldPawn)
	{
		Player->SetViewTarget(nullptr);
	}
	OldPawn->UnPossessed();
	OldPawn->ReceiveUnPossessed();
	OnUnPossess(OldPawn);
	ReceiveUnPossess(OldPawn);
}
