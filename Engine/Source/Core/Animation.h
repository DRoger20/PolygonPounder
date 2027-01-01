#pragma once

#include "Core/Skeleton.h"
#include "Core/System.h"

#include <glm/gtc/quaternion.hpp>

#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class FScene;

/** What a bone's position, rotation or scale is at one time of an animation. */
template <typename T>
struct TAnimationKey
{
	/** Seconds from the animation's beginning. */
	float Time = 0.0f;
	T Value{};
};

/** How an animation moves one bone, in the space of the bone it hangs from. Between keys it goes straight from one to
 * the next, and before the first and after the last it stays at them. What has no keys stays as in the skeleton. */
struct FAnimationTrack
{
	/** The bone's name. */
	std::string Bone;
	/** In order of time, as all keys are. */
	std::vector<TAnimationKey<glm::vec3>> Positions;
	std::vector<TAnimationKey<glm::quat>> Rotations;
	std::vector<TAnimationKey<glm::vec3>> Scales;

	/** Puts the bone where it is at a time. */
	void Sample(float Time, FTransformComponent& InOutTransform) const;
};

/**
 * Something that the game's code hears of when an animation comes to it: a foot is on the ground, a hand is at the
 * sword. Unreal's animation notifies.
 */
struct FAnimationEvent
{
	/** Seconds from the animation's beginning. */
	float Time = 0.0f;
	std::string Name;
};

/** One animation: a walk, a jump, a door that opens. */
struct FAnimationClip
{
	std::string Name;
	/** In seconds. 0 for a pose. */
	float Duration = 0.0f;
	/** The bones it moves. It leaves all others as they are in the skeleton. */
	std::vector<FAnimationTrack> Tracks;
	/** In order of time, and none after Duration. Model files have none: Core/AnimationEvents.h. */
	std::vector<FAnimationEvent> Events;

	/** Puts events in order, and those before the beginning or after the end to there. */
	void SetEvents(std::vector<FAnimationEvent> InEvents);
};

/**
 * Keeps a game's skeletons and animations, and poses the skeletons of a scene's animation players
 * (FAnimationPlayerComponent). It is to them what the renderer is to meshes: the asset manager loads them into it
 * (RegisterAnimationAssets).
 */
class FAnimationLibrary
{
public:
	/** Keeps a skeleton for good. */
	FSkeletonId AddSkeleton(FSkeleton Skeleton);
	FAnimationId AddAnimation(FAnimationClip Clip);
	/** Changes the events of an animation, for tools. */
	void SetEvents(FAnimationId Id, std::vector<FAnimationEvent> Events);

	/** Null for ids that are none. */
	const FSkeleton* FindSkeleton(FSkeletonId Id) const;
	const FAnimationClip* FindAnimation(FAnimationId Id) const;

	/**
	 * Plays the animations of all the scene's players and layers on by DeltaSeconds, and poses the skeletons. With 0
	 * only what the game changed counts. What events came is in FAnimationPlayback::Events then, for the next frame's
	 * code. Logs bones that are not there (FBoneAttachmentComponent, FAnimationLayerComponent), each once.
	 */
	void Update(FScene& Scene, float DeltaSeconds);

	/**
	 * Poses the skeletons where the players' and the layers' Position says, without any blending or time: how the
	 * editor shows a scene that is not playing. The only other thing it writes is Duration.
	 */
	void UpdatePoses(FScene& Scene);

private:
	/** The layers of each player that has any, in the order in which they lie over each other. */
	using FPlayerLayers = std::unordered_map<FEntity, std::vector<FEntity>>;

	static FPlayerLayers FindLayers(const FScene& Scene);

	/** The bone each of a clip's tracks moves in a skeleton, -1 for none. */
	const std::vector<int32>& GetTrackBones(FSkeletonId Skeleton, FAnimationId Animation);

	void ReportMissingBones(const FScene& Scene);

	/** Plays on by DeltaSeconds, what fades out too, and finds the events on the way. */
	void Advance(FAnimationPlayback& Playback, float DeltaSeconds) const;
	void AdvanceLayer(FAnimationLayerComponent& Layer, float DeltaSeconds) const;

	/** Poses bones as an animation does at a time; what it does not move, as in the skeleton. */
	void
	SamplePose(FSkeletonId Skeleton, FAnimationId Animation, float Position, std::vector<FTransformComponent>& Out);

	/**
	 * Mixes animations over each other, each by its weight, as poses or, with bAdditive, as what they add to one:
	 * positions to add, and rotations and scales to multiply with.
	 */
	void MixLayers(FSkeletonId Skeleton,
				   std::span<const FAnimationLayer> Layers,
				   bool bAdditive,
				   std::vector<FTransformComponent>& Out);

	/** Puts a layer that counts Alpha over BlendedPose. */
	void ApplyLayer(FSkeletonId Skeleton,
					const FAnimationLayerComponent& Layer,
					std::span<const FAnimationLayer> Mixed,
					float Alpha);

	/** The layers of a playback as they are mixed: what fades out first. */
	std::span<const FAnimationLayer> GatherMixed(const FAnimationPlayback& Playback);

	/** Begins a pose with what the player plays. False if there is no skeleton. */
	bool BeginPose(FAnimationPlayerComponent& Player, std::span<const FAnimationLayer> Mixed);
	/** Gives BlendedPose to the player. */
	void EndPose(FAnimationPlayerComponent& Player) const;

	std::vector<std::shared_ptr<const FSkeleton>> Skeletons;
	std::vector<std::unique_ptr<FAnimationClip>> Animations;
	std::map<std::pair<FSkeletonId, FAnimationId>, std::vector<int32>> TrackBones;
	/** The bones that something was looking for in vain, with the skeleton that does not have them, if any. */
	std::set<std::pair<const FSkeleton*, std::string>> MissingBones;
	/** Kept between calls for their memory. */
	std::vector<FTransformComponent> BlendedPose;
	std::vector<FTransformComponent> LayerPose;
	std::vector<FTransformComponent> SampledPose;
	std::vector<FTransformComponent> FirstPose;
	std::vector<uint8> LayerBones;
	std::vector<FAnimationLayer> MixedLayers;
};

/**
 * Plays the animations in a game. Add it after the systems that run the game's code, so that what that does shows in
 * the same frame.
 */
class FAnimationSystem : public FSystem
{
public:
	/** The library must outlive the system. */
	explicit FAnimationSystem(FAnimationLibrary& InLibrary) : Library(InLibrary) {}

	void OnUpdate(FScene& Scene, double DeltaSeconds) override;
	/** Time stands still, but an animation that a pause menu's code picks shows. */
	void OnPausedUpdate(FScene& Scene, double DeltaSeconds) override;

private:
	FAnimationLibrary& Library;
};
