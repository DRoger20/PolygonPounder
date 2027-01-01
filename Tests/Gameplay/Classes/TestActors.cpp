#include "TestActors.h"

#include <utility>

namespace
{
std::vector<std::string> Events;

const char* ToText(EEndPlayReason Reason)
{
	switch (Reason)
	{
		case EEndPlayReason::Destroyed:
			return "Destroyed";
		case EEndPlayReason::RemovedFromWorld:
			return "RemovedFromWorld";
		case EEndPlayReason::LevelTransition:
			return "LevelTransition";
		case EEndPlayReason::Quit:
			return "Quit";
	}
	return "";
}

void Record(const AActor& Actor, const std::string& Event)
{
	Events.push_back(Actor.GetName() + " " + Event);
}
} // namespace

std::vector<std::string> TakeGameplayEvents()
{
	return std::exchange(Events, {});
}

void RecordGameplayEvent(const AActor& Actor, const std::string& Event)
{
	Record(Actor, Event);
}

void RecordGameplayText(std::string Text)
{
	Events.push_back(std::move(Text));
}

bool URecorderComponent::bRecordTicks = false;

void URecorderComponent::BeginPlay()
{
	Super::BeginPlay();
	Record(*GetOwner(), GetName() + ".BeginPlay " + std::to_string(Amount));
}

void URecorderComponent::TickComponent(float DeltaSeconds)
{
	Super::TickComponent(DeltaSeconds);
	if (bRecordTicks)
	{
		Record(*GetOwner(), GetName() + ".Tick");
	}
}

void URecorderComponent::EndPlay(EEndPlayReason Reason)
{
	Record(*GetOwner(), GetName() + ".EndPlay " + ToText(Reason));
	Super::EndPlay(Reason);
}

void URecorderComponent::NotifyHit(AActor* Other)
{
	Record(*GetOwner(), GetName() + ".Hit " + Other->GetName());
}

void URecorderComponent::NotifyActorBeginOverlap(AActor* Other)
{
	Record(*GetOwner(), GetName() + ".BeginOverlap " + Other->GetName());
}

void URecorderComponent::NotifyJointBroken(AActor* Joint)
{
	Record(*GetOwner(), GetName() + ".JointBroken " + Joint->GetName());
}

void URecorderComponent::NotifyAnimationEvent(const FString& Event, AActor* Model)
{
	Record(*GetOwner(), GetName() + "." + Event + " " + Model->GetName());
}

std::function<void(ATestActor&)> ATestActor::OnBeginPlay;

ATestActor::ATestActor()
{
	Recorder = CreateDefaultSubobject<URecorderComponent>("Recorder");
}

void ATestActor::BeginPlay()
{
	Super::BeginPlay();
	Record(*this, "BeginPlay");
	if (OnBeginPlay)
	{
		OnBeginPlay(*this);
	}
}

void ATestActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	++NumTicks;
	LastTick = DeltaSeconds;
	if (URecorderComponent::bRecordTicks)
	{
		Record(*this, "Tick");
	}
	if (OnTick)
	{
		OnTick(*this);
	}
}

void ATestActor::FixedTick(float FixedDeltaSeconds)
{
	Super::FixedTick(FixedDeltaSeconds);
	++NumFixedTicks;
}

void ATestActor::EndPlay(EEndPlayReason Reason)
{
	Record(*this, std::string("EndPlay ") + ToText(Reason));
	if (OnEndPlay)
	{
		OnEndPlay(*this);
	}
	Super::EndPlay(Reason);
}

void ATestActor::NotifyImpact(const FImpact& Impact)
{
	LastImpact = Impact;
	Super::NotifyImpact(Impact);
}

void ATestActor::NotifyHit(AActor* Other)
{
	Record(*this, "Hit " + Other->GetName());
}

void ATestActor::NotifyEndHit(AActor* Other)
{
	Record(*this, std::string("EndHit ") + (Other->IsPendingKill() ? "a destroyed actor" : Other->GetName()));
}

void ATestActor::NotifyActorBeginOverlap(AActor* Other)
{
	Record(*this, "BeginOverlap " + Other->GetName());
}

void ATestActor::NotifyJointBroken(AActor* Joint)
{
	Record(*this, "JointBroken " + Joint->GetName());
	if (OnJointBroken)
	{
		OnJointBroken(*this);
	}
}

void ATestActor::NotifyAnimationEvent(const FString& Event, AActor* Model)
{
	Record(*this, Event + " " + Model->GetName());
	if (Event == "End")
	{
		Destroy();
	}
}

void ATestActor::NotifyActorEndOverlap(AActor* Other)
{
	Record(*this, std::string("EndOverlap ") + (Other->IsPendingKill() ? "a destroyed actor" : Other->GetName()));
}
