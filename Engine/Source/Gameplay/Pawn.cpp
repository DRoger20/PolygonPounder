#include "Gameplay/Pawn.h"

#include "Gameplay/Controller.h"
#include "Gameplay/PlayerController.h"
#include "Gameplay/World.h"

bool APawn::IsPlayerControlled() const
{
	return Controller != nullptr && Controller->IsLocalPlayerController();
}

void APawn::SpawnDefaultController()
{
	if (AIControllerClass.Get() == nullptr || Controller != nullptr || GetWorld() == nullptr || IsPendingKill())
	{
		return;
	}
	if (AController* NewController = GetWorld()->SpawnActor(AIControllerClass, GetActorLocation(), GetActorQuat()))
	{
		NewController->bMadeForPawn = true;
		NewController->Possess(this);
	}
}

void APawn::DisableInput(const APlayerController* PlayerController)
{
	if (PlayerController == nullptr || PlayerController == Controller)
	{
		bInputEnabled = false;
	}
}

void APawn::EnableInput(const APlayerController* PlayerController)
{
	if (PlayerController == nullptr || PlayerController == Controller)
	{
		bInputEnabled = true;
	}
}

void APawn::AddMovementInput(const FVector& WorldDirection, float ScaleValue)
{
	PendingMovementInput += WorldDirection * ScaleValue;
}

FVector APawn::ConsumeMovementInputVector()
{
	LastMovementInput = PendingMovementInput;
	PendingMovementInput = FVector(0.0f);
	return LastMovementInput;
}

void APawn::AddControllerYawInput(float Value)
{
	if (APlayerController* Player = Cast<APlayerController>(Controller))
	{
		Player->AddYawInput(Value);
	}
}

void APawn::AddControllerPitchInput(float Value)
{
	if (APlayerController* Player = Cast<APlayerController>(Controller))
	{
		Player->AddPitchInput(Value);
	}
}

void APawn::AddControllerRollInput(float Value)
{
	if (APlayerController* Player = Cast<APlayerController>(Controller))
	{
		Player->AddRollInput(Value);
	}
}

FRotator APawn::GetControlRotation() const
{
	return Controller != nullptr ? Controller->GetControlRotation() : GetActorRotation();
}

void APawn::FaceRotation(const FRotator& NewControlRotation)
{
	if (!bUseControllerRotationYaw && !bUseControllerRotationPitch && !bUseControllerRotationRoll)
	{
		return;
	}
	const FRotator Current = GetActorRotation();
	SetActorRotation(FRotator(bUseControllerRotationPitch ? NewControlRotation.Pitch : Current.Pitch,
							  bUseControllerRotationYaw ? NewControlRotation.Yaw : Current.Yaw,
							  bUseControllerRotationRoll ? NewControlRotation.Roll : Current.Roll));
}
