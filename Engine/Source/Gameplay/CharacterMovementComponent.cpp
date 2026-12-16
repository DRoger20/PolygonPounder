#include "Gameplay/CharacterMovementComponent.h"

#include "Gameplay/Actor.h"
#include "Gameplay/Character.h"
#include "Gameplay/MathUtility.h"

#include <algorithm>
#include <cmath>

void UCharacterMovementComponent::BeginPlay()
{
	AActor* Actor = GetOwner();
	if (!Actor->FindComponent<FCharacterComponent>())
	{
		Actor->AddComponent<FCharacterComponent>();
	}
	if (!Actor->FindComponent<FColliderComponent>())
	{
		FColliderComponent& Collider = *Actor->AddComponent<FColliderComponent>();
		Collider.Shape = EColliderShape::Capsule;
		Collider.HalfExtents = FVector(0.35f, 0.55f, 0.35f);
		Collider.Offset = FVector(0.0f, 0.9f, 0.0f);
	}
}

void UCharacterMovementComponent::TickComponent(float DeltaSeconds)
{
	const TComponentRef<FCharacterComponent> Character = GetOwner()->FindComponent<FCharacterComponent>();
	if (!Character)
	{
		return;
	}
	APawn* Pawn = Cast<APawn>(GetOwner());
	FVector Input = Pawn != nullptr ? Pawn->ConsumeMovementInputVector() : FVector(0.0f);
	// It walks along the ground, unless it flies (without gravity).
	if (Character->GravityScale != 0.0f)
	{
		Input.y = 0.0f;
	}
	const float Length = glm::length(Input);
	if (Length > 1.0f)
	{
		Input /= Length;
	}
	Character->Move = Input * MaxWalkSpeed;

	if (ACharacter* Jumper = Cast<ACharacter>(Pawn); Jumper != nullptr && Jumper->bPressedJump)
	{
		Jumper->bPressedJump = false;
		DoJump();
	}

	if (bOrientRotationToMovement && Input.x * Input.x + Input.z * Input.z > FMath::KindaSmallNumber)
	{
		// Forward is -Z, and yaw grows to the left.
		const float TargetYaw = FMath::RadiansToDegrees(std::atan2(-Input.x, -Input.z));
		const FRotator Rotation = GetOwner()->GetActorRotation();
		const float Step = RotationRate * DeltaSeconds;
		const float Turn = FMath::Clamp(FMath::FindDeltaAngleDegrees(Rotation.Yaw, TargetYaw), -Step, Step);
		GetOwner()->SetActorRotation(FRotator(Rotation.Pitch, Rotation.Yaw + Turn, Rotation.Roll));
	}
}

bool UCharacterMovementComponent::IsMovingOnGround() const
{
	const FCharacterComponent* Character = GetOwner()->FindComponent<FCharacterComponent>().Get();
	return Character != nullptr && Character->bOnGround;
}

FVector UCharacterMovementComponent::GetVelocity() const
{
	const FCharacterComponent* Character = GetOwner()->FindComponent<FCharacterComponent>().Get();
	return Character != nullptr ? Character->Velocity : FVector(0.0f);
}

bool UCharacterMovementComponent::DoJump()
{
	const TComponentRef<FCharacterComponent> Character = GetOwner()->FindComponent<FCharacterComponent>();
	if (!Character || !Character->bOnGround)
	{
		return false;
	}
	Character->Velocity.y = std::max(Character->Velocity.y, JumpZVelocity);
	return true;
}
