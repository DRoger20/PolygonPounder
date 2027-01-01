#pragma once

#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"

#include "Gameplay/ActorComponent.generated.h"

class AActor;

/** Why an actor and its components end. */
enum class EEndPlayReason : uint8
{
	/** The actor was destroyed, or its entity was. */
	Destroyed,
	/** A component was taken off its actor, or the actor's class was changed. */
	RemovedFromWorld,
	/** Another level plays from now on, or this one anew (UWorld::OpenLevel). */
	LevelTransition,
	/** The game ends, or the editor stops playing. */
	Quit,
};

/** How an actor met another one, with colliders that are solid for each other. */
struct FImpact
{
	/** The other actor, never null. */
	AActor* Other = nullptr;
	/** Where they met. */
	FVector Location{0.0f};
	/** Points from the other's surface to this actor. */
	FVector Normal{0.0f, 1.0f, 0.0f};
	/** How fast they came together there, in metres per second along Normal. */
	float Speed = 0.0f;
	/** How hard that was, in newton seconds: the change of momentum that stopped them. */
	float Impulse = 0.0f;
	/** The actor whose collider was touched: this one, or one below it whose collider is a part of its body. */
	AActor* Collider = nullptr;
	/** The same of the other one. */
	AActor* OtherCollider = nullptr;
};

/** When an actor or component ticks. Set it in the constructor. */
struct FTickFunction
{
	bool bCanEverTick = true;
	/** Seconds between ticks, or 0 to tick every frame. Tick then gets the time since the last one. */
	float TickInterval = 0.0f;
	/** Ticks on while the game is paused (UWorld::SetGamePaused), as a pause menu that moves does. */
	bool bTickEvenWhenPaused = false;

private:
	friend class UWorld;

	/** A frame passes: true if it is time to tick, with the seconds since the last time. */
	bool Advance(float DeltaSeconds, bool bGamePaused, float& OutSeconds);

	float SecondsSinceTick = 0.0f;
};

/**
 * A reusable part of an actor's behaviour, such as health or an inventory. Actors make theirs in their constructor
 * (CreateDefaultSubobject), and the editor adds more to single entities. Derive from it with UCLASS.
 */
UCLASS(Abstract)
class UActorComponent : public UObject
{
	GENERATED_BODY()

public:
	/** When the game starts, or the component's actor appears in it: before the actor's own BeginPlay. */
	virtual void BeginPlay() {}

	/** Every frame, after its actor's Tick. */
	virtual void TickComponent(float DeltaSeconds) { (void)DeltaSeconds; }

	/** When the component or its actor goes, or the game ends, after the actor's own EndPlay. */
	virtual void EndPlay(EEndPlayReason Reason) { (void)Reason; }

	/** The actor started to touch another, or stopped: see AActor. Other is never null. */
	virtual void NotifyImpact(const FImpact& Impact) { NotifyHit(Impact.Other); }
	virtual void NotifyHit(AActor* Other) { (void)Other; }
	virtual void NotifyEndHit(AActor* Other) { (void)Other; }
	virtual void NotifyActorBeginOverlap(AActor* Other) { (void)Other; }
	virtual void NotifyActorEndOverlap(AActor* Other) { (void)Other; }

	/** A joint that held the actor broke: see AActor. */
	virtual void NotifyJointBroken(AActor* Joint) { (void)Joint; }
	virtual void NotifyAnimationEvent(const FString& Event, AActor* Model)
	{
		(void)Event;
		(void)Model;
	}

	/** The actor it is part of. Null in its constructor. */
	AActor* GetOwner() const { return Owner; }
	UWorld* GetWorld() const;

	/** The name CreateDefaultSubobject gave it, or its class's. */
	const std::string& GetName() const { return Name; }

	FTickFunction PrimaryComponentTick;

private:
	friend class AActor;
	friend class UWorld;

	AActor* Owner = nullptr;
	std::string Name;
	/** Added by the entity's list of classes (FActorClassComponent), rather than by code. */
	bool bFromEntity = false;
	bool bHasBegunPlay = false;
};
