#include "Gameplay/PlayerController.h"

#include "Gameplay/InputComponent.h"
#include "Gameplay/MathUtility.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/SpringArmComponent.h"
#include "Gameplay/World.h"

#include <vector>

namespace
{
/** A spring arm holds the camera: one is on an entity between it and the pawn. */
bool IsOnSpringArm(UWorld& PlayWorld, FEntity Camera, FEntity Pawn)
{
	const FScene& PlayScene = PlayWorld.GetScene();
	for (FEntity Entity = PlayScene.GetParent(Camera); !Entity.IsNull() && Entity != Pawn;
		 Entity = PlayScene.GetParent(Entity))
	{
		const AActor* Actor = PlayWorld.GetActor(Entity);
		if (Actor != nullptr && Actor->FindComponentByClass<USpringArmComponent>() != nullptr)
		{
			return true;
		}
	}
	return false;
}
} // namespace

APlayerController::APlayerController()
{
	InputComponent = CreateDefaultSubobject<UInputComponent>("InputComponent");
}

bool APlayerController::IsInputKeyDown(FKey Key) const
{
	return GetWorld() != nullptr && Key.IsDown(GetWorld()->GetInput());
}

bool APlayerController::WasInputKeyJustPressed(FKey Key) const
{
	return GetWorld() != nullptr && Key.WasPressed(GetWorld()->GetInput());
}

bool APlayerController::WasInputKeyJustReleased(FKey Key) const
{
	return GetWorld() != nullptr && Key.WasReleased(GetWorld()->GetInput());
}

float APlayerController::GetInputKeyValue(FKey Key) const
{
	return GetWorld() != nullptr ? Key.GetValue(GetWorld()->GetInput()) : 0.0f;
}

bool APlayerController::IsGamepadConnected() const
{
	return GetWorld() != nullptr && GetWorld()->GetInput().IsGamepadConnected();
}

bool APlayerController::IsUsingGamepad() const
{
	return GetWorld() != nullptr && GetWorld()->GetInput().IsUsingGamepad();
}

void APlayerController::TickPlayerInput(bool bGamePaused)
{
	UWorld* PlayWorld = GetWorld();
	if (PlayWorld == nullptr || IsPendingKill())
	{
		return;
	}
	if (!bInputSetUp)
	{
		bInputSetUp = true;
		SetupInputComponent();
	}

	// The pawn's bindings come first, as they do in Unreal.
	const FInputState& Input = PlayWorld->GetInput();
	const FPlayerInput& Mappings = PlayWorld->GetPlayerInput();
	if (const APawn* CurrentPawn = GetPawn(); IsValid(CurrentPawn) && IsValid(CurrentPawn->GetInputComponent()))
	{
		UInputComponent& PawnInput = *CurrentPawn->GetInputComponent();
		if (CurrentPawn->InputEnabled())
		{
			PawnInput.ProcessInput(Input, Mappings, bGamePaused);
		}
		else
		{
			PawnInput.SkipInput(Input, Mappings);
		}
	}
	if (IsValid(InputComponent))
	{
		InputComponent->ProcessInput(Input, Mappings, bGamePaused);
	}

	if (bGamePaused)
	{
		RotationInput = FRotator();
		PlayWorld->GetScene().SetActiveCamera(FindViewCamera());
		return;
	}

	// Unreal's directions: positive yaw input turns right, where yaw grows to the left here, and positive pitch input
	// looks down.
	FRotator Rotation = GetControlRotation();
	Rotation.Yaw = FMath::UnwindDegrees(Rotation.Yaw - RotationInput.Yaw * InputYawScale);
	Rotation.Pitch = FMath::Clamp(Rotation.Pitch - RotationInput.Pitch * InputPitchScale, -89.0f, 89.0f);
	Rotation.Roll = FMath::UnwindDegrees(Rotation.Roll - RotationInput.Roll * InputRollScale);
	RotationInput = FRotator();
	SetControlRotation(Rotation);

	APawn* CurrentPawn = GetPawn();
	if (IsValid(CurrentPawn))
	{
		CurrentPawn->FaceRotation(Rotation);
	}

	const FEntity Camera = FindViewCamera();
	FScene& PlayScene = PlayWorld->GetScene();
	PlayScene.SetActiveCamera(Camera);
	if (IsValid(CurrentPawn) && CurrentPawn->bCameraUsesControlRotation && !Camera.IsNull() &&
		PlayScene.IsAncestorOf(CurrentPawn->GetEntity(), Camera) &&
		!IsOnSpringArm(*PlayWorld, Camera, CurrentPawn->GetEntity()))
	{
		if (AActor* CameraActor = PlayWorld->GetActor(Camera))
		{
			CameraActor->SetActorRotation(Rotation);
		}
	}
}

FEntity APlayerController::FindViewCamera() const
{
	if (!IsValid(ViewTarget) || GetWorld() == nullptr)
	{
		return NullEntity;
	}
	const FScene& PlayScene = GetWorld()->GetScene();
	std::vector<FEntity> Entities{ViewTarget->GetEntity()};
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		const FEntity Candidate = Entities[Index];
		if (!PlayScene.GetRegistry().IsValid(Candidate))
		{
			continue;
		}
		if (PlayScene.GetRegistry().HasComponent<FCameraComponent>(Candidate))
		{
			return Candidate;
		}
		const std::vector<FEntity>& Children = PlayScene.GetChildren(Candidate);
		Entities.insert(Entities.end(), Children.begin(), Children.end());
	}
	return NullEntity;
}
