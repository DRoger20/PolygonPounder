#pragma once

#include "Gameplay/Actor.h"
#include "Gameplay/World.h"

#include <functional>
#include <string>
#include <vector>

#include "TestActors.generated.h"

/** What the test classes were told, in order: "Name Event". Tests take it, which empties it. */
std::vector<std::string> TakeGameplayEvents();
/** Adds "<the actor's name> <Event>" to it. */
void RecordGameplayEvent(const AActor& Actor, const std::string& Event);
/** Adds a text to it that is about no actor. */
void RecordGameplayText(std::string Text);

/** Writes down what happens to it. */
UCLASS()
class URecorderComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	void BeginPlay() override;
	void TickComponent(float DeltaSeconds) override;
	void EndPlay(EEndPlayReason Reason) override;
	void NotifyHit(AActor* Other) override;
	void NotifyActorBeginOverlap(AActor* Other) override;
	void NotifyJointBroken(AActor* Joint) override;
	void NotifyAnimationEvent(const FString& Event, AActor* Model) override;

	UPROPERTY(EditAnywhere)
	int32 Amount = 5;

	/** Tests turn this on to see ticks. */
	static bool bRecordTicks;
};

/** An actor with a property of every type, and a component of its own. */
UCLASS()
class ATestActor : public AActor
{
	GENERATED_BODY()

public:
	ATestActor();

	void BeginPlay() override;
	void Tick(float DeltaSeconds) override;
	void FixedTick(float FixedDeltaSeconds) override;
	void EndPlay(EEndPlayReason Reason) override;
	void NotifyImpact(const FImpact& Impact) override;
	void NotifyHit(AActor* Other) override;
	void NotifyEndHit(AActor* Other) override;
	void NotifyActorBeginOverlap(AActor* Other) override;
	void NotifyActorEndOverlap(AActor* Other) override;
	void NotifyJointBroken(AActor* Joint) override;
	void NotifyAnimationEvent(const FString& Event, AActor* Model) override;

	/** Whether it is open. */
	UPROPERTY(EditAnywhere, Category = "Test")
	bool bOpen = true;

	UPROPERTY(EditAnywhere)
	int32 Count = -3;

	UPROPERTY(EditAnywhere)
	uint32 Mask = 7;

	UPROPERTY(EditAnywhere)
	float Speed = 1.5f;

	UPROPERTY(EditAnywhere)
	FVector2D Size = FVector2D(1.0f, 2.0f);

	UPROPERTY(EditAnywhere)
	FVector Offset = FVector(1.0f, 2.0f, 3.0f);

	UPROPERTY(EditAnywhere)
	FVector4 Color = FVector4(0.25f, 0.5f, 0.75f, 1.0f);

	UPROPERTY(EditAnywhere)
	FQuat Turn = FQuat(1.0f, 0.0f, 0.0f, 0.0f);

	UPROPERTY(EditAnywhere)
	FRotator Angles = FRotator(10.0f, 20.0f, 30.0f);

	UPROPERTY(EditAnywhere)
	FString Title = "Untitled";

	UPROPERTY(EditAnywhere)
	FEntity Marker;

	UPROPERTY(EditAnywhere)
	FSoundAsset Sound;

	UPROPERTY(EditAnywhere)
	ATestActor* Target = nullptr;

	UPROPERTY(EditAnywhere)
	TSubclassOf<ATestActor> Spawned;

	UPROPERTY(VisibleAnywhere)
	int32 NumTicks = 0;

	UPROPERTY()
	TObjectPtr<URecorderComponent> Recorder = nullptr;

	UPROPERTY()
	TArray<AActor*> Friends;

	UPROPERTY()
	TArray<TObjectPtr<UActorComponent>> Parts;

	float LastTick = 0.0f;
	int32 NumFixedTicks = 0;
	FImpact LastImpact;

	/** What it does besides, for single tests. */
	std::function<void(ATestActor&)> OnTick;
	std::function<void(ATestActor&)> OnEndPlay;
	std::function<void(ATestActor&)> OnJointBroken;
	static std::function<void(ATestActor&)> OnBeginPlay;

private:
	/** Private members can be properties too. */
	UPROPERTY(EditAnywhere)
	float Secret = 0.5f;

public:
	float GetSecret() const { return Secret; }
};

UCLASS()
class ADerivedActor : public ATestActor
{
	GENERATED_BODY()

public:
	ADerivedActor() { Speed = 9.0f; }

	UPROPERTY(EditAnywhere)
	float Extra = 4.0f;
};

/** Cannot be placed. */
UCLASS(Abstract)
class AAbstractActor : public AActor
{
	GENERATED_BODY()
};

/** Made by the game, as a game mode is: the editor does not offer it. */
UCLASS(NotPlaceable)
class AUnplacedActor : public AActor
{
	GENERATED_BODY()
};

/** Placeable again, below a class that is not. */
UCLASS(Placeable)
class APlacedAgainActor : public AUnplacedActor
{
	GENERATED_BODY()
};

/** Not placeable, as its base. */
UCLASS()
class AStillUnplacedActor : public AUnplacedActor
{
	GENERATED_BODY()
};
