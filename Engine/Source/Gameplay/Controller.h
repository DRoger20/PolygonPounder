#pragma once

#include "Gameplay/Actor.h"

#include "Gameplay/Controller.generated.h"

class APawn;

/**
 * What controls a pawn, after Unreal's: the player (APlayerController) or code. It is an actor without a place of its
 * own, holding where it looks (the control rotation), which its pawn turns with.
 */
UCLASS(NotPlaceable)
class AController : public AActor
{
	GENERATED_BODY()

public:
	/**
	 * Takes control of a pawn. Its pawn of before is let go of first, and the pawn's controller of before lets go of
	 * it. The control rotation becomes the pawn's rotation. A player controller also gives the pawn its input
	 * (APawn::SetupPlayerInputComponent) and looks through its camera.
	 */
	UFUNCTION(BlueprintCallable)
	void Possess(APawn* InPawn);
	/** Lets go of its pawn, if it has one. */
	UFUNCTION(BlueprintCallable)
	void UnPossess();

	UFUNCTION(BlueprintPure)
	APawn* GetPawn() const { return Pawn; }
	template <typename T>
	T* GetPawn() const
	{
		return Cast<T>(Pawn);
	}

	/** Where it looks, which its pawn turns with as APawn::bUseControllerRotationYaw and its sisters say. */
	UFUNCTION(BlueprintPure)
	FRotator GetControlRotation() const { return ControlRotation; }
	UFUNCTION(BlueprintCallable)
	void SetControlRotation(const FRotator& NewRotation) { ControlRotation = NewRotation; }

	/** It took control of a pawn: OnPossess for Blueprints, and after it. */
	UFUNCTION(BlueprintImplementableEvent)
	void ReceivePossess(APawn* InPawn);
	/** It let go of its pawn: OnUnPossess for Blueprints, and after it. */
	UFUNCTION(BlueprintImplementableEvent)
	void ReceiveUnPossess(APawn* OldPawn);

	/** The player's controller, rather than code's. */
	virtual bool IsLocalPlayerController() const { return false; }

protected:
	/** After it took control of a pawn. */
	virtual void OnPossess(APawn* InPawn) { (void)InPawn; }
	/** After it let go of its pawn, which is still given. */
	virtual void OnUnPossess(APawn* OldPawn) { (void)OldPawn; }

private:
	friend class APawn;
	friend class UWorld;

	/** Its pawn is gone, or another controller's: lets go of it, and goes too if it was made for it. */
	void LosePawn();

	UPROPERTY()
	APawn* Pawn = nullptr;
	FRotator ControlRotation;
	/** APawn::SpawnDefaultController made it. */
	bool bMadeForPawn = false;
};
