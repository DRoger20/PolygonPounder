#include "Core/Animation.h"

#include "Core/Log.h"
#include "Core/Scene.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace
{
/** More animations than this never fade out at once. */
constexpr size_t MaxFadingAnimations = 8;

glm::vec3 Mix(const glm::vec3& A, const glm::vec3& B, float Alpha)
{
	return glm::mix(A, B, Alpha);
}

glm::quat Mix(const glm::quat& A, const glm::quat& B, float Alpha)
{
	// The short way round: a quaternion and its negative are the same rotation.
	return glm::normalize(glm::slerp(A, B, Alpha));
}

template <typename T>
void SampleKeys(const std::vector<TAnimationKey<T>>& Keys, float Time, T& InOutValue)
{
	if (Keys.empty())
	{
		return;
	}
	const auto Next = std::upper_bound(
		Keys.begin(), Keys.end(), Time, [](float At, const TAnimationKey<T>& Key) { return At < Key.Time; });
	if (Next == Keys.begin() || Next == Keys.end())
	{
		InOutValue = Next == Keys.begin() ? Next->Value : Keys.back().Value;
		return;
	}
	// Next is later than Time, and the one before it is not: they cannot be at the same time.
	const TAnimationKey<T>& Last = *(Next - 1);
	InOutValue = Mix(Last.Value, Next->Value, (Time - Last.Time) / (Next->Time - Last.Time));
}

/** Where Position is in an animation that long: wrapped around when it loops, and held at its ends otherwise. */
float KeepInAnimation(float Position, float Duration, bool bLoop)
{
	if (!std::isfinite(Position) || Duration <= 0.0f)
	{
		return 0.0f;
	}
	if (!bLoop)
	{
		return std::clamp(Position, 0.0f, Duration);
	}
	// The very end is kept, so that Position can show and set the last pose.
	if (Position >= 0.0f && Position <= Duration)
	{
		return Position;
	}
	const float Wrapped = std::fmod(Position, Duration);
	return Wrapped < 0.0f ? Wrapped + Duration : Wrapped;
}

float GetRate(const FAnimationPlayerComponent& Player)
{
	return Player.bPlaying && std::isfinite(Player.PlayRate) ? Player.PlayRate : 0.0f;
}
} // namespace

void FAnimationTrack::Sample(float Time, FTransformComponent& InOutTransform) const
{
	SampleKeys(Positions, Time, InOutTransform.Position);
	SampleKeys(Rotations, Time, InOutTransform.Rotation);
	SampleKeys(Scales, Time, InOutTransform.Scale);
}

FSkeletonId FAnimationLibrary::AddSkeleton(FSkeleton Skeleton)
{
	Skeletons.push_back(std::make_shared<const FSkeleton>(std::move(Skeleton)));
	return static_cast<FSkeletonId>(Skeletons.size() - 1);
}

FAnimationId FAnimationLibrary::AddAnimation(FAnimationClip Clip)
{
	Animations.push_back(std::make_unique<const FAnimationClip>(std::move(Clip)));
	return static_cast<FAnimationId>(Animations.size() - 1);
}

const FSkeleton* FAnimationLibrary::FindSkeleton(FSkeletonId Id) const
{
	return Id < Skeletons.size() ? Skeletons[Id].get() : nullptr;
}

const FAnimationClip* FAnimationLibrary::FindAnimation(FAnimationId Id) const
{
	return Id < Animations.size() ? Animations[Id].get() : nullptr;
}

const std::vector<int32>& FAnimationLibrary::GetTrackBones(FSkeletonId Skeleton, FAnimationId Animation)
{
	const auto [Found, bAdded] = TrackBones.try_emplace({Skeleton, Animation});
	if (bAdded)
	{
		for (const FAnimationTrack& Track : Animations[Animation]->Tracks)
		{
			Found->second.push_back(Skeletons[Skeleton]->FindBone(Track.Bone));
		}
	}
	return Found->second;
}

void FAnimationLibrary::Evaluate(FAnimationPlayerComponent& Player, const FAnimationLayer* Layers, size_t NumLayers)
{
	if (Player.SkeletonId >= Skeletons.size())
	{
		Player.Pose = FSkeletonPose{};
		return;
	}
	const std::shared_ptr<const FSkeleton>& Skeleton = Skeletons[Player.SkeletonId];
	const std::vector<FSkeletonBone>& Bones = Skeleton->GetBones();
	BlendedPose.resize(Bones.size());
	for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
	{
		BlendedPose[Bone] = Bones[Bone].Rest;
	}
	for (const FAnimationLayer& Layer : std::span(Layers, NumLayers))
	{
		LayerPose.resize(Bones.size());
		for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
		{
			LayerPose[Bone] = Bones[Bone].Rest;
		}
		if (const FAnimationClip* Clip = FindAnimation(Layer.AnimationId))
		{
			const std::vector<int32>& ClipBones = GetTrackBones(Player.SkeletonId, Layer.AnimationId);
			for (size_t Track = 0; Track < Clip->Tracks.size(); ++Track)
			{
				if (ClipBones[Track] >= 0)
				{
					Clip->Tracks[Track].Sample(Layer.Position, LayerPose[static_cast<size_t>(ClipBones[Track])]);
				}
			}
		}
		if (Layer.Weight >= 1.0f)
		{
			std::swap(BlendedPose, LayerPose);
			continue;
		}
		for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
		{
			FTransformComponent& Blended = BlendedPose[Bone];
			Blended.Position = Mix(Blended.Position, LayerPose[Bone].Position, Layer.Weight);
			Blended.Rotation = Mix(Blended.Rotation, LayerPose[Bone].Rotation, Layer.Weight);
			Blended.Scale = Mix(Blended.Scale, LayerPose[Bone].Scale, Layer.Weight);
		}
	}

	Player.Pose.Skeleton = Skeleton;
	Player.Pose.BoneToModel.resize(Bones.size());
	for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
	{
		const glm::mat4 ToParent = BlendedPose[Bone].GetLocalMatrix();
		Player.Pose.BoneToModel[Bone] =
			Bones[Bone].Parent < 0 ? ToParent
								   : Player.Pose.BoneToModel[static_cast<size_t>(Bones[Bone].Parent)] * ToParent;
	}
}

void FAnimationLibrary::Update(FScene& Scene, float DeltaSeconds)
{
	Scene.GetRegistry().ForEach<FAnimationPlayerComponent>(
		[this, DeltaSeconds](FEntity, FAnimationPlayerComponent& Player)
		{
			const bool bBlends = std::isfinite(Player.BlendTime) && Player.BlendTime > 0.0f;
			const bool bOther = Player.Current && Player.Current->AnimationId != Player.AnimationId;
			if (!Player.Current)
			{
				Player.Current.emplace();
			}
			else if (bOther || Player.bRestart)
			{
				// A position from the game's code is where the new one starts; the last one's is not.
				if (bOther && Player.Position == Player.Current->Position)
				{
					Player.Position = 0.0f;
				}
				if (bBlends)
				{
					if (Player.Previous.size() == MaxFadingAnimations)
					{
						// The one that shows the least goes. All others lie over the first.
						Player.Previous.erase(std::min_element(Player.Previous.begin() + 1,
															   Player.Previous.end(),
															   [](const FAnimationLayer& A, const FAnimationLayer& B)
															   { return A.Weight < B.Weight; }));
					}
					Player.Previous.push_back(*Player.Current);
				}
				Player.Current->Weight = 0.0f;
			}
			Player.bRestart = false;

			FAnimationLayer& Current = *Player.Current;
			Current.Weight = bBlends ? std::min(Current.Weight + DeltaSeconds / Player.BlendTime, 1.0f) : 1.0f;
			if (Current.Weight >= 1.0f)
			{
				Player.Previous.clear();
			}
			for (FAnimationLayer& Layer : Player.Previous)
			{
				const FAnimationClip* Clip = FindAnimation(Layer.AnimationId);
				Layer.Position = KeepInAnimation(Layer.Position + DeltaSeconds * Layer.PlayRate,
												 Clip != nullptr ? Clip->Duration : 0.0f,
												 Layer.bLoop);
			}

			const FAnimationClip* Clip = FindAnimation(Player.AnimationId);
			const float Rate = GetRate(Player);
			Player.Duration = Clip != nullptr ? Clip->Duration : 0.0f;
			const float Reached = Player.Position + DeltaSeconds * Rate;
			Player.Position = KeepInAnimation(Reached, Player.Duration, Player.bLoop);
			Player.bFinished = Clip != nullptr && !Player.bLoop &&
							   (Player.PlayRate < 0.0f ? Reached <= 0.0f : Reached >= Player.Duration);
			Current.AnimationId = Player.AnimationId;
			Current.Position = Player.Position;
			Current.PlayRate = Rate;
			Current.bLoop = Player.bLoop;

			BlendedLayers.assign(Player.Previous.begin(), Player.Previous.end());
			BlendedLayers.push_back(Current);
			Evaluate(Player, BlendedLayers.data(), BlendedLayers.size());
		});
	ReportMissingBones(Scene);
}

void FAnimationLibrary::ReportMissingBones(const FScene& Scene)
{
	const FRegistry& Registry = Scene.GetRegistry();
	Registry.ForEach<FBoneAttachmentComponent>(
		[&](FEntity Entity, const FBoneAttachmentComponent& Attachment)
		{
			const FEntity Player = Scene.FindAnimationPlayer(Scene.GetParent(Entity));
			const FSkeleton* Skeleton =
				Player.IsNull() ? nullptr
								: Registry.GetComponent<FAnimationPlayerComponent>(Player).Pose.Skeleton.get();
			if (Attachment.Bone.empty() || (Skeleton != nullptr && Skeleton->FindBone(Attachment.Bone) >= 0) ||
				!MissingBones.emplace(Skeleton, Attachment.Bone).second)
			{
				return;
			}
			PP_LOG(Animation,
				   Warning,
				   "'%s' is attached to the bone '%s', %s",
				   Registry.GetComponent<FNameComponent>(Entity).Name.c_str(),
				   Attachment.Bone.c_str(),
				   Skeleton != nullptr ? "which its model does not have"
									   : "but no entity above it has a skeleton (AnimationPlayer)");
		});
}

void FAnimationLibrary::UpdatePoses(FScene& Scene)
{
	Scene.GetRegistry().ForEach<FAnimationPlayerComponent>(
		[this](FEntity, FAnimationPlayerComponent& Player)
		{
			const FAnimationClip* Clip = FindAnimation(Player.AnimationId);
			Player.Duration = Clip != nullptr ? Clip->Duration : 0.0f;
			FAnimationLayer Layer;
			Layer.AnimationId = Player.AnimationId;
			Layer.Position = KeepInAnimation(Player.Position, Player.Duration, Player.bLoop);
			Evaluate(Player, &Layer, 1);
		});
}

void FAnimationSystem::OnUpdate(FScene& Scene, double DeltaSeconds)
{
	Library.Update(Scene, static_cast<float>(DeltaSeconds));
}

void FAnimationSystem::OnPausedUpdate(FScene& Scene, double DeltaSeconds)
{
	(void)DeltaSeconds;
	Library.Update(Scene, 0.0f);
}
