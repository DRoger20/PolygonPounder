#include "Gameplay/SpringArmComponent.h"

#include "Gameplay/Actor.h"
#include "Gameplay/MathUtility.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/World.h"

#include <algorithm>

APawn* USpringArmComponent::GetOwningPawn() const
{
	for (AActor* Actor = GetOwner(); Actor != nullptr; Actor = Actor->GetAttachParentActor())
	{
		if (APawn* Pawn = Cast<APawn>(Actor))
		{
			return Pawn;
		}
	}
	return nullptr;
}

void USpringArmComponent::TickComponent(float DeltaSeconds)
{
	AActor* Boom = GetOwner();
	UWorld* PlayWorld = GetWorld();
	if (Boom == nullptr || PlayWorld == nullptr)
	{
		return;
	}
	APawn* Pawn = GetOwningPawn();
	if (bUsePawnControlRotation && Pawn != nullptr)
	{
		Boom->SetActorRotation(Pawn->GetControlRotation());
	}
	const FQuat Rotation = Boom->GetActorQuat();

	FVector Origin = Boom->GetActorLocation();
	if (bEnableCameraLag)
	{
		Origin = bHasLaggedOrigin ? FMath::VInterpTo(LaggedOrigin, Origin, DeltaSeconds, CameraLagSpeed) : Origin;
		LaggedOrigin = Origin;
		bHasLaggedOrigin = true;
	}

	ArmLength = std::max(TargetArmLength, 0.0f);
	if (bDoCollisionTest && ArmLength > 0.0f)
	{
		FHitResult Hit;
		const FVector Behind = Rotation * FVector(0.0f, 0.0f, 1.0f);
		if (PlayWorld->LineTraceSingle(Hit, Origin, Origin + Behind * ArmLength, Pawn))
		{
			ArmLength = std::max(Hit.Distance - ProbeSize, 0.0f);
		}
	}
	SocketLocation = Origin + Rotation * (FVector(0.0f, 0.0f, ArmLength) + SocketOffset);

	for (const FEntity Child : PlayWorld->GetScene().GetChildren(Boom->GetEntity()))
	{
		if (AActor* Attached = PlayWorld->GetActor(Child))
		{
			Attached->SetActorLocation(SocketLocation);
		}
	}
}
