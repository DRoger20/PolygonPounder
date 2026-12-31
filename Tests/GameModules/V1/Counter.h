#pragma once

#include "Gameplay/Actor.h"
#include "Gameplay/GameInstance.h"

#include "Counter.generated.h"

/** A component that only the module knows. */
struct FModuleDataComponent
{
	int32 Value = 0;
};

/** Counts ticks, in the first version of the module. */
UCLASS()
class ACounter : public AActor
{
	GENERATED_BODY()

public:
	void BeginPlay() override;
	void Tick(float DeltaSeconds) override;

	/** How much each tick adds. */
	UPROPERTY(EditAnywhere)
	int32 Step = 1;

	UPROPERTY(VisibleAnywhere)
	int32 Count = 0;
};

/** Counts the levels that were played. */
UCLASS()
class UCounterInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	~UCounterInstance() override;
	void Init() override;
	void Shutdown() override;

	int32 NumLevels = 0;
};

/** Only in the first version. */
UCLASS()
class UOldComponent : public UActorComponent
{
	GENERATED_BODY()
};
