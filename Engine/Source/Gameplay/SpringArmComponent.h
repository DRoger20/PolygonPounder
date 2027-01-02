#pragma once

#include "Gameplay/ActorComponent.h"
#include "Gameplay/GameTypes.h"

#include "Gameplay/SpringArmComponent.generated.h"

class APawn;

/**
 * Holds a camera at a distance behind a pawn, after Unreal's: for third person games. Put it on an entity of its own
 * below the pawn (the camera boom), at the point to look at, with the camera's entity below that. Every frame it turns
 * the boom with the pawn's controller (bUsePawnControlRotation) and puts the entities below it TargetArmLength metres
 * behind the boom, which is +Z since cameras look along -Z, so they look at it. Something in between (bDoCollisionTest)
 * shortens the arm, so the camera stays in front of walls; the pawn itself is ignored. A camera below a spring arm
 * turns with the arm, not with the controller (APawn::bCameraUsesControlRotation).
 */
UCLASS()
class USpringArmComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** Metres from the boom to the camera, with nothing in between. */
	UPROPERTY(EditAnywhere)
	float TargetArmLength = 3.0f;

	/** Moves the end of the arm along the boom's own axes (+X right, +Y up), for a camera over the shoulder. */
	UPROPERTY(EditAnywhere)
	FVector SocketOffset{0.0f};

	/** The boom turns where the pawn's controller looks; otherwise it keeps its own rotation below the pawn. */
	UPROPERTY(EditAnywhere)
	bool bUsePawnControlRotation = false;

	/** The arm is shortened by what is between the boom and the camera. */
	UPROPERTY(EditAnywhere)
	bool bDoCollisionTest = true;

	/** Metres the camera keeps from what shortens the arm. */
	UPROPERTY(EditAnywhere)
	float ProbeSize = 0.12f;

	/** The camera follows the boom's movement smoothly rather than at once (not its turns). */
	UPROPERTY(EditAnywhere)
	bool bEnableCameraLag = false;

	/** How fast a lagging camera catches up: about the share of the way it goes in a second. */
	UPROPERTY(EditAnywhere)
	float CameraLagSpeed = 10.0f;

	void TickComponent(float DeltaSeconds) override;

	/** Metres from the boom to the camera in the last frame, after collisions shortened it. */
	UFUNCTION(BlueprintPure)
	float GetArmLength() const { return ArmLength; }

	/** Where the camera was put in the last frame, in the world. */
	UFUNCTION(BlueprintPure)
	FVector GetSocketLocation() const { return SocketLocation; }

	/** The pawn the boom belongs to: its owner's, or the closest one above it. Null if there is none. */
	APawn* GetOwningPawn() const;

private:
	float ArmLength = 0.0f;
	FVector SocketLocation{0.0f};
	/** Where the lagging arm's start was in the last frame. */
	FVector LaggedOrigin{0.0f};
	bool bHasLaggedOrigin = false;
};
