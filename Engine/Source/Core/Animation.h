#pragma once

#include "Core/Skeleton.h"
#include "Core/System.h"

#include <glm/gtc/quaternion.hpp>

#include <map>
#include <memory>
#include <set>
#include <string>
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

/** One animation: a walk, a jump, a door that opens. */
struct FAnimationClip
{
	std::string Name;
	/** In seconds. 0 for a pose. */
	float Duration = 0.0f;
	/** The bones it moves. It leaves all others as they are in the skeleton. */
	std::vector<FAnimationTrack> Tracks;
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

	/** Null for ids that are none. */
	const FSkeleton* FindSkeleton(FSkeletonId Id) const;
	const FAnimationClip* FindAnimation(FAnimationId Id) const;

	/**
	 * Plays the animations of all the scene's players on by DeltaSeconds, and poses their skeletons. With 0 only what
	 * the game changed counts. Logs attachments to bones that are not there (FBoneAttachmentComponent), each once.
	 */
	void Update(FScene& Scene, float DeltaSeconds);

	/**
	 * Poses the skeletons where the players' Position says, without any blending or time: how the editor shows a scene
	 * that is not playing. The only other thing it writes is Duration.
	 */
	void UpdatePoses(FScene& Scene);

private:
	/** The bone each of a clip's tracks moves in a skeleton, -1 for none. */
	const std::vector<int32>& GetTrackBones(FSkeletonId Skeleton, FAnimationId Animation);

	void ReportMissingBones(const FScene& Scene);

	/** Poses a skeleton with animations blended over each other, each by its weight. */
	void Evaluate(FAnimationPlayerComponent& Player, const FAnimationLayer* Layers, size_t NumLayers);

	std::vector<std::shared_ptr<const FSkeleton>> Skeletons;
	std::vector<std::unique_ptr<const FAnimationClip>> Animations;
	std::map<std::pair<FSkeletonId, FAnimationId>, std::vector<int32>> TrackBones;
	/** The bones that attachments were looking for in vain, with the skeleton that does not have them, if any. */
	std::set<std::pair<const FSkeleton*, std::string>> MissingBones;
	/** Kept between calls for their memory. */
	std::vector<FTransformComponent> BlendedPose;
	std::vector<FTransformComponent> LayerPose;
	std::vector<FAnimationLayer> BlendedLayers;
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
