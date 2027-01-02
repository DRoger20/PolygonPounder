#pragma once

#include "Gameplay/Actor.h"

#include "TestBlueprints.generated.h"

/** What a C++ class can give to the Blueprints that derive from it. */
UCLASS(Abstract)
class ATestDoor : public AActor
{
	GENERATED_BODY()

public:
	/** Opens it that far, and says so. */
	UFUNCTION(BlueprintCallable, Category = "Door")
	bool Open(float Degrees = 90.0f, bool bLoud = true, const FVector& Push = FVector(0.0f, 0.0f, -1.0f));

	UFUNCTION(BlueprintPure)
	FString Describe(const AActor* Visitor, const FString& Words) const;

	/** Whoever derives from it says what happens. */
	UFUNCTION(BlueprintImplementableEvent)
	void OnOpened(float Degrees, AActor* By, const FString& How, bool bLoud);

	/** Only for C++. */
	UFUNCTION()
	void Close() { Angle = 0.0f; }

	UPROPERTY(BlueprintReadOnly)
	float Angle = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bLocked = false;

	UPROPERTY(BlueprintReadWrite)
	TArray<FString> Visitors;

	/** Not for Blueprints. */
	UPROPERTY()
	int32 Secret = 1;
};
