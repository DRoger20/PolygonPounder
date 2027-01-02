#pragma once

#include "Core/Components.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/ComponentRef.h"
#include "Gameplay/GameTypes.h"

#include "Gameplay/CharacterAnimationComponent.generated.h"

/**
 * Shows how a character moves: plays its standing, walking, running, jumping and falling animations on the model it has
 * (the AnimationPlayer of its entity, or of the first one below it), blending from one to the next. It is what a simple
 * animation blueprint does in Unreal. Add it to an ACharacter, or to any actor that moves, whose model then only needs
 * the animations: one that is not set is left out, and the closest other one plays.
 */
UCLASS()
class UCharacterAnimationComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere)
	FAnimationAsset Idle;
	UPROPERTY(EditAnywhere)
	FAnimationAsset Walk;
	UPROPERTY(EditAnywhere)
	FAnimationAsset Run;
	/** Plays once when it jumps, and stays in its last pose until it lands, unless there is a Fall. */
	UPROPERTY(EditAnywhere)
	FAnimationAsset Jump;
	/** Goes round while it is in the air, after Jump. */
	UPROPERTY(EditAnywhere)
	FAnimationAsset Fall;

	/**
	 * Metres per second that Walk and Run were made for. They play faster or slower as the character does, so that its
	 * feet stay on the ground, and it runs from the middle between the two.
	 */
	UPROPERTY(EditAnywhere)
	float WalkSpeed = 1.5f;
	UPROPERTY(EditAnywhere)
	float RunSpeed = 4.0f;

	void TickComponent(float DeltaSeconds) override;

	/**
	 * Plays an animation once over all that, such as an attack, and then goes on with what the character does. Called
	 * again it starts anew. With a bone, such as the lowest one of the spine, it only moves that and all that hangs
	 * from it, and the legs go on walking: reloading, waving (an AnimationLayer on the model's entity, which is added
	 * if it has none). False if there is no such animation, or no model to play it on.
	 */
	UFUNCTION(BlueprintCallable)
	bool PlayAnimation(FAnimationAsset Animation, float PlayRate = 1.0f, const FString& FromBone = FString());
	/** Ends what PlayAnimation started. */
	UFUNCTION(BlueprintCallable)
	void StopAnimation();
	/** What PlayAnimation started has not come to its end. */
	UFUNCTION(BlueprintPure)
	bool IsPlayingAnimation() const { return Playing.IsValid(); }

private:
	/** The animation for what the character does, and how fast it plays. */
	void PlayMovement(FAnimationPlayerComponent& Player, float DeltaSeconds);

	FAnimationAsset Playing;
	/** Where Playing plays, if that is only on some bones. */
	TComponentRef<FAnimationLayerComponent> PlayingLayer;
	float SecondsInAir = 0.0f;
	/** It left the ground by itself, and Jump has not come to its end. */
	bool bJumping = false;
	bool bRunning = false;
};
