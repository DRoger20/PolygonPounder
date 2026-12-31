#pragma once

#include "Gameplay/GameInstance.h"
#include "Gameplay/SaveGame.h"
#include "TestActors.h"

#include "TestSaves.generated.h"

/** Lasts between the levels of a test, and writes down when it starts and ends. */
UCLASS()
class UTestGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	void Init() override;
	void Shutdown() override;

	int32 Score = 0;

	/** Of the level that plays: null in the next one. */
	UPROPERTY()
	ATestActor* Hero = nullptr;
};

/** A save game with a property of every type it can have, and some it cannot save. */
UCLASS()
class UTestSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	bool bWon = false;

	UPROPERTY()
	int32 Coins = 1;

	UPROPERTY()
	uint32 Seed = 7;

	UPROPERTY()
	float Health = 100.0f;

	UPROPERTY()
	FVector Place = FVector(0.0f);

	UPROPERTY()
	FRotator Facing;

	UPROPERTY()
	FString Level;

	UPROPERTY()
	FMeshAsset Hat;

	UPROPERTY()
	TSubclassOf<ATestActor> Companion;

	UPROPERTY()
	TArray<int32> Times;

	UPROPERTY()
	TArray<bool> Doors;

	UPROPERTY()
	TArray<FString> Names;

	UPROPERTY()
	TArray<FVector> Path;

	UPROPERTY()
	TArray<TSubclassOf<ATestActor>> Party;

	/** Not saved: only for this run. */
	UPROPERTY(Transient)
	int32 NumLoaded = 5;

	/** Not saved: these are others the next time. */
	UPROPERTY()
	FEntity Marker;

	UPROPERTY()
	ATestActor* Hero = nullptr;

	UPROPERTY()
	TArray<FEntity> Markers;
};

UCLASS()
class UDerivedSaveGame : public UTestSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Gems = 0;
};

UCLASS()
class UOtherSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Coins = 0;
};
