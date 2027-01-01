#include "Gameplay/CharacterAnimationComponent.h"

#include "Gameplay/Actor.h"
#include "Gameplay/World.h"

#include <algorithm>
#include <cmath>

namespace
{
/** Metres per second below which it stands. */
constexpr float StandingSpeed = 0.1f;
/** Metres per second upwards above which it jumps, rather than walking up something. */
constexpr float JumpingSpeed = 1.0f;
/** How long it may be off the ground before it falls: going down stairs is no falling. */
constexpr float FallingSeconds = 0.15f;

void Play(FAnimationPlayerComponent& Player, const FAnimationAsset& Animation, bool bLoop, float PlayRate)
{
	Player.AnimationId = Animation.Id;
	Player.bLoop = bLoop;
	Player.PlayRate = PlayRate;
	Player.bPlaying = true;
}

/** How fast an animation plays that was made for a speed. */
float GetRate(float Speed, float MadeFor)
{
	return MadeFor > 0.0f ? Speed / MadeFor : 1.0f;
}
} // namespace

void UCharacterAnimationComponent::TickComponent(float DeltaSeconds)
{
	const TComponentRef<FAnimationPlayerComponent> Player =
		GetOwner()->FindComponentInChildren<FAnimationPlayerComponent>();
	if (!Player)
	{
		return;
	}
	// The game's code can also put another one on the player itself, which ends it too.
	const FAnimationPlayback& Playback = PlayingLayer ? static_cast<const FAnimationPlayback&>(*PlayingLayer)
													  : static_cast<const FAnimationPlayback&>(*Player);
	if (Playing.IsValid() && (Playback.bFinished || Playback.AnimationId != Playing.Id))
	{
		Playing = FAnimationAsset();
		PlayingLayer = {};
	}
	if (!Playing.IsValid() || PlayingLayer)
	{
		PlayMovement(*Player, DeltaSeconds);
	}
}

void UCharacterAnimationComponent::PlayMovement(FAnimationPlayerComponent& Player, float DeltaSeconds)
{
	const FCharacterComponent* Character = GetOwner()->FindComponent<FCharacterComponent>().Get();
	const FVector Velocity = GetOwner()->GetVelocity();
	// Without gravity it flies or swims, which is no falling.
	const bool bOnGround = Character == nullptr || Character->bOnGround || Character->GravityScale == 0.0f;
	const bool bWasInAir = SecondsInAir > 0.0f;
	SecondsInAir = bOnGround ? 0.0f : SecondsInAir + DeltaSeconds;
	if (bOnGround)
	{
		bJumping = false;
	}
	else if (!bWasInAir && Velocity.y > JumpingSpeed && Jump.IsValid())
	{
		bJumping = true;
		Player.Play(Jump.Id, false);
		Player.PlayRate = 1.0f;
	}
	if (bJumping && (!Fall.IsValid() || !Player.bFinished))
	{
		return;
	}
	bJumping = false;
	if (SecondsInAir > FallingSeconds && (Fall.IsValid() || Jump.IsValid()))
	{
		Play(Player, Fall.IsValid() ? Fall : Jump, Fall.IsValid(), 1.0f);
		return;
	}

	float Speed = std::hypot(Velocity.x, Velocity.z);
	if (Character != nullptr)
	{
		// One that does not walk stands on what moves it, such as a platform.
		Speed = std::min(Speed, std::hypot(Character->Move.x, Character->Move.z));
	}
	// A little less than what made it run keeps it running, or it would go back and forth between the two.
	const float RunsFrom = (WalkSpeed + RunSpeed) * (bRunning ? 0.45f : 0.5f);
	bRunning = Speed >= RunsFrom;
	const bool bShowRun = Run.IsValid() && (bRunning || !Walk.IsValid());
	if (Speed < StandingSpeed && Idle.IsValid())
	{
		Play(Player, Idle, true, 1.0f);
	}
	else if (bShowRun)
	{
		Play(Player, Run, true, GetRate(Speed, RunSpeed));
	}
	else if (Walk.IsValid())
	{
		Play(Player, Walk, true, GetRate(Speed, WalkSpeed));
	}
	else if (Idle.IsValid())
	{
		Play(Player, Idle, true, 1.0f);
	}
}

bool UCharacterAnimationComponent::PlayAnimation(FAnimationAsset Animation, float PlayRate, const FString& FromBone)
{
	const TComponentRef<FAnimationPlayerComponent> Player =
		GetOwner()->FindComponentInChildren<FAnimationPlayerComponent>();
	if (!Player || !Animation.IsValid())
	{
		return false;
	}
	StopAnimation();
	Playing = Animation;
	if (!FromBone.empty())
	{
		AActor* const Model = GetOwner()->GetWorld()->GetActor(Player.GetEntity());
		PlayingLayer = Model->FindComponent<FAnimationLayerComponent>();
		if (!PlayingLayer)
		{
			PlayingLayer = Model->AddComponent<FAnimationLayerComponent>();
		}
		PlayingLayer->Bone = FromBone;
		PlayingLayer->Play(Animation.Id, false);
		PlayingLayer->PlayRate = PlayRate;
		return true;
	}
	Player->Play(Animation.Id, false);
	Player->PlayRate = PlayRate;
	bJumping = false;
	return true;
}

void UCharacterAnimationComponent::StopAnimation()
{
	if (PlayingLayer && PlayingLayer->AnimationId == Playing.Id)
	{
		PlayingLayer->Stop();
	}
	PlayingLayer = {};
	Playing = FAnimationAsset();
}
