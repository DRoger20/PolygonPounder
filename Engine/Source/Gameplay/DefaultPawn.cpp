#include "Gameplay/DefaultPawn.h"

#include "Gameplay/InputComponent.h"
#include "Gameplay/World.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
struct FDefaultAxisKey
{
	const char* Axis;
	FKey Key;
	float Scale;
};
} // namespace

ADefaultPawn::ADefaultPawn()
{
	// It flies where it looks.
	bUseControllerRotationPitch = true;
}

void ADefaultPawn::BeginPlay()
{
	Super::BeginPlay();
	// Without a camera below it, the pawn is one.
	std::vector<FEntity> Entities{GetEntity()};
	const FScene& PlayScene = GetWorld()->GetScene();
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		if (PlayScene.GetRegistry().HasComponent<FCameraComponent>(Entities[Index]))
		{
			return;
		}
		const std::vector<FEntity>& Children = PlayScene.GetChildren(Entities[Index]);
		Entities.insert(Entities.end(), Children.begin(), Children.end());
	}
	AddComponent<FCameraComponent>();
}

void ADefaultPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	FVector Input = ConsumeMovementInputVector();
	const float Length = glm::length(Input);
	if (Length > 1.0f)
	{
		Input /= Length;
	}
	if (Length > 0.0f)
	{
		AddActorWorldOffset(Input * (MaxSpeed * DeltaSeconds));
	}
}

void ADefaultPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	// Unreal's keys for its default pawn, unless the project says otherwise.
	const FDefaultAxisKey Keys[] = {
		{"DefaultPawn_MoveForward", EKey::W, 1.0f},
		{"DefaultPawn_MoveForward", EKey::S, -1.0f},
		{"DefaultPawn_MoveForward", EKey::Up, 1.0f},
		{"DefaultPawn_MoveForward", EKey::Down, -1.0f},
		{"DefaultPawn_MoveForward", EGamepadAxis::LeftY, 1.0f},
		{"DefaultPawn_MoveRight", EKey::D, 1.0f},
		{"DefaultPawn_MoveRight", EKey::A, -1.0f},
		{"DefaultPawn_MoveRight", EKey::Right, 1.0f},
		{"DefaultPawn_MoveRight", EKey::Left, -1.0f},
		{"DefaultPawn_MoveRight", EGamepadAxis::LeftX, 1.0f},
		{"DefaultPawn_MoveUp", EKey::E, 1.0f},
		{"DefaultPawn_MoveUp", EKey::Space, 1.0f},
		{"DefaultPawn_MoveUp", EKey::Q, -1.0f},
		{"DefaultPawn_MoveUp", EKey::C, -1.0f},
		{"DefaultPawn_MoveUp", EGamepadButton::FaceBottom, 1.0f},
		{"DefaultPawn_MoveUp", EGamepadButton::LeftThumbstick, 1.0f},
		{"DefaultPawn_MoveUp", EGamepadButton::RightThumbstick, -1.0f},
		{"DefaultPawn_Turn", FKey::MouseX(), 0.15f},
		{"DefaultPawn_LookUp", FKey::MouseY(), -0.15f},
		{"DefaultPawn_TurnRate", EGamepadAxis::RightX, 120.0f},
		{"DefaultPawn_LookUpRate", EGamepadAxis::RightY, -90.0f},
	};
	FPlayerInput& Mappings = GetWorld()->GetPlayerInput();
	std::vector<std::string> Known;
	for (const FDefaultAxisKey& Key : Keys)
	{
		if (Mappings.HasAxis(Key.Axis) && std::find(Known.begin(), Known.end(), Key.Axis) == Known.end())
		{
			continue;
		}
		Known.push_back(Key.Axis);
		Mappings.AddAxisMapping(Key.Axis, Key.Key, Key.Scale);
	}
	PlayerInputComponent->BindAxis("DefaultPawn_MoveForward", this, &ADefaultPawn::MoveForward);
	PlayerInputComponent->BindAxis("DefaultPawn_MoveRight", this, &ADefaultPawn::MoveRight);
	PlayerInputComponent->BindAxis("DefaultPawn_MoveUp", this, &ADefaultPawn::MoveUp);
	PlayerInputComponent->BindAxis("DefaultPawn_Turn", this, &ADefaultPawn::Turn);
	PlayerInputComponent->BindAxis("DefaultPawn_LookUp", this, &ADefaultPawn::LookUp);
	PlayerInputComponent->BindAxis("DefaultPawn_TurnRate", this, &ADefaultPawn::TurnAtRate);
	PlayerInputComponent->BindAxis("DefaultPawn_LookUpRate", this, &ADefaultPawn::LookUpAtRate);
}

void ADefaultPawn::MoveForward(float Value)
{
	if (Value != 0.0f)
	{
		AddMovementInput(GetControlRotation().Vector(), Value);
	}
}

void ADefaultPawn::MoveRight(float Value)
{
	if (Value != 0.0f)
	{
		AddMovementInput(GetControlRotation().Quaternion() * FVector(1.0f, 0.0f, 0.0f), Value);
	}
}

void ADefaultPawn::MoveUp(float Value)
{
	if (Value != 0.0f)
	{
		AddMovementInput(FVector(0.0f, 1.0f, 0.0f), Value);
	}
}

void ADefaultPawn::Turn(float Value)
{
	AddControllerYawInput(Value);
}

void ADefaultPawn::LookUp(float Value)
{
	AddControllerPitchInput(Value);
}

void ADefaultPawn::TurnAtRate(float Rate)
{
	AddControllerYawRate(Rate);
}

void ADefaultPawn::LookUpAtRate(float Rate)
{
	AddControllerPitchRate(Rate);
}
