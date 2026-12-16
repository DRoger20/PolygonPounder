#pragma once

#include "Gameplay/Actor.h"

#include "Counter.generated.h"

/** Counts ticks, in the second version of the module. */
UCLASS()
class ACounter : public AActor
{
	GENERATED_BODY()

public:
	void BeginPlay() override;
	void Tick(float DeltaSeconds) override;

	UPROPERTY(EditAnywhere)
	int32 Step = 10;

	/** New in this version. */
	UPROPERTY(EditAnywhere)
	FString Label = "Second";

	UPROPERTY(VisibleAnywhere)
	int32 Count = 0;
};
