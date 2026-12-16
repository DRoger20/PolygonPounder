#include "Gameplay/ActorComponent.h"

#include "Gameplay/Actor.h"

#include <utility>

bool FTickFunction::Advance(float DeltaSeconds, float& OutSeconds)
{
	if (!bCanEverTick)
	{
		return false;
	}
	SecondsSinceTick += DeltaSeconds;
	if (SecondsSinceTick < TickInterval)
	{
		return false;
	}
	OutSeconds = std::exchange(SecondsSinceTick, 0.0f);
	return true;
}

UWorld* UActorComponent::GetWorld() const
{
	return Owner != nullptr ? Owner->GetWorld() : nullptr;
}
