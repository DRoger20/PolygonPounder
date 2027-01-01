#include "Core/Animation.h"

#include "Core/Log.h"
#include "Core/Scene.h"

#include <algorithm>
#include <cmath>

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

void MixInto(FTransformComponent& InOutTransform, const FTransformComponent& Other, float Alpha)
{
	InOutTransform.Position = Mix(InOutTransform.Position, Other.Position, Alpha);
	InOutTransform.Rotation = Mix(InOutTransform.Rotation, Other.Rotation, Alpha);
	InOutTransform.Scale = Mix(InOutTransform.Scale, Other.Scale, Alpha);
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

float GetRate(const FAnimationPlayback& Playback)
{
	return Playback.bPlaying && std::isfinite(Playback.PlayRate) ? Playback.PlayRate : 0.0f;
}

/** Calls Hear with each event from Begin to End, which may be earlier, in the order in which they come. The one at
 * Begin itself is only heard with bFromBegin: it was part of the way that led there. */
template <typename FunctionType>
void ForEachEvent(const FAnimationClip& Clip, float Begin, float End, bool bFromBegin, FunctionType&& Hear)
{
	if (End >= Begin)
	{
		for (const FAnimationEvent& Event : Clip.Events)
		{
			if (Event.Time <= End && (bFromBegin ? Event.Time >= Begin : Event.Time > Begin))
			{
				Hear(Event);
			}
		}
		return;
	}
	for (size_t Index = Clip.Events.size(); Index-- > 0;)
	{
		const FAnimationEvent& Event = Clip.Events[Index];
		if (Event.Time >= End && (bFromBegin ? Event.Time <= Begin : Event.Time < Begin))
		{
			Hear(Event);
		}
	}
}

/**
 * Where an animation is that was at Position and has played on by Seconds, which is negative backwards. Hear is called
 * with the events on the way.
 */
template <typename FunctionType>
float PlayOn(
	const FAnimationClip& Clip, float Position, float Seconds, bool bLoop, bool bFromPosition, FunctionType&& Hear)
{
	const float Duration = Clip.Duration;
	if (!std::isfinite(Seconds))
	{
		return Position;
	}
	if (Duration <= 0.0f)
	{
		ForEachEvent(Clip, 0.0f, 0.0f, bFromPosition, Hear);
		return 0.0f;
	}
	// After a long wait it does not say again what it would have said a hundred times.
	constexpr float MaxRounds = 3.0f;
	float Left = Seconds;
	if (bLoop && std::abs(Left) > (MaxRounds + 1.0f) * Duration)
	{
		Left = std::fmod(Left, Duration) + std::copysign(MaxRounds * Duration, Left);
	}
	const float FirstTime = Seconds < 0.0f ? Duration : 0.0f;
	const float LastTime = Seconds < 0.0f ? 0.0f : Duration;
	while (true)
	{
		const float End = std::clamp(Position + Left, 0.0f, Duration);
		ForEachEvent(Clip, Position, End, bFromPosition, Hear);
		Left -= End - Position;
		Position = End;
		// The very end is kept, until it goes on from there.
		if (!bLoop || Position != LastTime || Left == 0.0f || (Left < 0.0f) != (Seconds < 0.0f))
		{
			return Position;
		}
		Position = FirstTime;
		bFromPosition = true;
	}
}

float GetWeight(const FAnimationLayerComponent& Layer)
{
	return std::isfinite(Layer.Weight) ? std::clamp(Layer.Weight, 0.0f, 1.0f) : 0.0f;
}

/** What turns A into B, for a scale: 1 where A is nothing. */
glm::vec3 DivideScales(const glm::vec3& B, const glm::vec3& A)
{
	return glm::vec3(A.x != 0.0f ? B.x / A.x : 1.0f, A.y != 0.0f ? B.y / A.y : 1.0f, A.z != 0.0f ? B.z / A.z : 1.0f);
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

void FAnimationClip::SetEvents(std::vector<FAnimationEvent> InEvents)
{
	Events = std::move(InEvents);
	for (FAnimationEvent& Event : Events)
	{
		Event.Time = std::isfinite(Event.Time) ? std::clamp(Event.Time, 0.0f, std::max(Duration, 0.0f)) : 0.0f;
	}
	std::stable_sort(Events.begin(),
					 Events.end(),
					 [](const FAnimationEvent& A, const FAnimationEvent& B) { return A.Time < B.Time; });
}

FAnimationId FAnimationLibrary::AddAnimation(FAnimationClip Clip)
{
	Clip.SetEvents(std::move(Clip.Events));
	Animations.push_back(std::make_unique<FAnimationClip>(std::move(Clip)));
	return static_cast<FAnimationId>(Animations.size() - 1);
}

void FAnimationLibrary::SetEvents(FAnimationId Id, std::vector<FAnimationEvent> Events)
{
	if (Id < Animations.size())
	{
		Animations[Id]->SetEvents(std::move(Events));
	}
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

FAnimationLibrary::FPlayerLayers FAnimationLibrary::FindLayers(const FScene& Scene)
{
	FPlayerLayers Layers;
	Scene.GetRegistry().ForEach<FAnimationLayerComponent>(
		[&](FEntity Entity, const FAnimationLayerComponent&)
		{
			if (const FEntity Player = Scene.FindAnimationPlayer(Entity); !Player.IsNull())
			{
				Layers[Player].push_back(Entity);
			}
		});
	for (auto& [Player, Entities] : Layers)
	{
		if (Entities.size() < 2)
		{
			continue;
		}
		std::vector<FEntity> InOrder;
		std::vector<FEntity> Below = {Player};
		while (!Below.empty())
		{
			const FEntity Entity = Below.back();
			Below.pop_back();
			if (std::find(Entities.begin(), Entities.end(), Entity) != Entities.end())
			{
				InOrder.push_back(Entity);
			}
			const std::vector<FEntity>& Children = Scene.GetChildren(Entity);
			Below.insert(Below.end(), Children.rbegin(), Children.rend());
		}
		Entities = std::move(InOrder);
	}
	return Layers;
}

void FAnimationLibrary::SamplePose(FSkeletonId Skeleton,
								   FAnimationId Animation,
								   float Position,
								   std::vector<FTransformComponent>& Out)
{
	const std::vector<FSkeletonBone>& Bones = Skeletons[Skeleton]->GetBones();
	Out.resize(Bones.size());
	for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
	{
		Out[Bone] = Bones[Bone].Rest;
	}
	const FAnimationClip* Clip = FindAnimation(Animation);
	if (Clip == nullptr)
	{
		return;
	}
	const std::vector<int32>& ClipBones = GetTrackBones(Skeleton, Animation);
	for (size_t Track = 0; Track < Clip->Tracks.size(); ++Track)
	{
		if (ClipBones[Track] >= 0)
		{
			Clip->Tracks[Track].Sample(Position, Out[static_cast<size_t>(ClipBones[Track])]);
		}
	}
}

void FAnimationLibrary::MixLayers(FSkeletonId Skeleton,
								  std::span<const FAnimationLayer> Layers,
								  bool bAdditive,
								  std::vector<FTransformComponent>& Out)
{
	const size_t NumBones = Skeletons[Skeleton]->GetBones().size();
	if (bAdditive)
	{
		Out.assign(NumBones, FTransformComponent{});
	}
	else
	{
		SamplePose(Skeleton, InvalidAnimationId, 0.0f, Out);
	}
	for (const FAnimationLayer& Layer : Layers)
	{
		SamplePose(Skeleton, Layer.AnimationId, Layer.Position, SampledPose);
		if (bAdditive)
		{
			SamplePose(Skeleton, Layer.AnimationId, 0.0f, FirstPose);
			for (size_t Bone = 0; Bone < NumBones; ++Bone)
			{
				FTransformComponent& Moved = SampledPose[Bone];
				const FTransformComponent& First = FirstPose[Bone];
				Moved.Position -= First.Position;
				Moved.Rotation = Moved.Rotation * glm::inverse(First.Rotation);
				Moved.Scale = DivideScales(Moved.Scale, First.Scale);
			}
		}
		if (Layer.Weight >= 1.0f)
		{
			std::swap(Out, SampledPose);
			continue;
		}
		for (size_t Bone = 0; Bone < NumBones; ++Bone)
		{
			MixInto(Out[Bone], SampledPose[Bone], Layer.Weight);
		}
	}
}

void FAnimationLibrary::ApplyLayer(FSkeletonId Skeleton,
								   const FAnimationLayerComponent& Layer,
								   std::span<const FAnimationLayer> Mixed,
								   float Alpha)
{
	const FSkeleton& Bones = *Skeletons[Skeleton];
	const int32 Top = Layer.Bone.empty() ? 0 : Bones.FindBone(Layer.Bone);
	if (!(Alpha > 0.0f) || Top < 0)
	{
		return;
	}
	MixLayers(Skeleton, Mixed, Layer.bAdditive, LayerPose);
	const size_t NumBones = LayerPose.size();
	LayerBones.assign(NumBones, Layer.Bone.empty() ? 1 : 0);
	for (size_t Bone = static_cast<size_t>(Top); Bone < NumBones; ++Bone)
	{
		const int32 Parent = Bones.GetBones()[Bone].Parent;
		if (Bone == static_cast<size_t>(Top) || (Parent >= 0 && LayerBones[static_cast<size_t>(Parent)] != 0))
		{
			LayerBones[Bone] = 1;
		}
		if (LayerBones[Bone] == 0)
		{
			continue;
		}
		FTransformComponent& Blended = BlendedPose[Bone];
		const FTransformComponent& Over = LayerPose[Bone];
		if (!Layer.bAdditive)
		{
			MixInto(Blended, Over, Alpha);
			continue;
		}
		Blended.Position += Over.Position * Alpha;
		Blended.Rotation =
			glm::normalize(Mix(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), Over.Rotation, Alpha) * Blended.Rotation);
		Blended.Scale *= glm::mix(glm::vec3(1.0f), Over.Scale, Alpha);
	}
}

std::span<const FAnimationLayer> FAnimationLibrary::GatherMixed(const FAnimationPlayback& Playback)
{
	MixedLayers.assign(Playback.Previous.begin(), Playback.Previous.end());
	if (Playback.Current)
	{
		MixedLayers.push_back(*Playback.Current);
	}
	return MixedLayers;
}

bool FAnimationLibrary::BeginPose(FAnimationPlayerComponent& Player, std::span<const FAnimationLayer> Mixed)
{
	if (Player.SkeletonId >= Skeletons.size())
	{
		Player.Pose = FSkeletonPose{};
		return false;
	}
	MixLayers(Player.SkeletonId, Mixed, false, BlendedPose);
	return true;
}

void FAnimationLibrary::EndPose(FAnimationPlayerComponent& Player) const
{
	const std::vector<FSkeletonBone>& Bones = Skeletons[Player.SkeletonId]->GetBones();
	Player.Pose.Skeleton = Skeletons[Player.SkeletonId];
	Player.Pose.BoneToModel.resize(Bones.size());
	for (size_t Bone = 0; Bone < Bones.size(); ++Bone)
	{
		const glm::mat4 ToParent = BlendedPose[Bone].GetLocalMatrix();
		Player.Pose.BoneToModel[Bone] =
			Bones[Bone].Parent < 0 ? ToParent
								   : Player.Pose.BoneToModel[static_cast<size_t>(Bones[Bone].Parent)] * ToParent;
	}
}

void FAnimationLibrary::Advance(FAnimationPlayback& Playback, float DeltaSeconds) const
{
	const bool bBlends = std::isfinite(Playback.BlendTime) && Playback.BlendTime > 0.0f;
	const bool bOther = Playback.Current && Playback.Current->AnimationId != Playback.AnimationId;
	if (!Playback.Current)
	{
		Playback.Current.emplace();
		Playback.bJumped = true;
	}
	else if (bOther || Playback.bRestart)
	{
		// A position from the game's code is where the new one starts; the last one's is not.
		if (bOther && Playback.Position == Playback.Current->Position)
		{
			Playback.Position = 0.0f;
		}
		if (bBlends)
		{
			if (Playback.Previous.size() == MaxFadingAnimations)
			{
				// The one that shows the least goes. All others lie over the first.
				Playback.Previous.erase(std::min_element(Playback.Previous.begin() + 1,
														 Playback.Previous.end(),
														 [](const FAnimationLayer& A, const FAnimationLayer& B)
														 { return A.Weight < B.Weight; }));
			}
			Playback.Previous.push_back(*Playback.Current);
		}
		Playback.Current->Weight = 0.0f;
		Playback.bJumped = true;
	}
	else if (Playback.Position != Playback.Current->Position)
	{
		Playback.bJumped = true;
	}
	Playback.bRestart = false;

	FAnimationLayer& Current = *Playback.Current;
	Current.Weight = bBlends ? std::min(Current.Weight + DeltaSeconds / Playback.BlendTime, 1.0f) : 1.0f;
	if (Current.Weight >= 1.0f)
	{
		Playback.Previous.clear();
	}
	for (FAnimationLayer& Layer : Playback.Previous)
	{
		const FAnimationClip* Clip = FindAnimation(Layer.AnimationId);
		Layer.Position = KeepInAnimation(
			Layer.Position + DeltaSeconds * Layer.PlayRate, Clip != nullptr ? Clip->Duration : 0.0f, Layer.bLoop);
	}

	const FAnimationClip* Clip = FindAnimation(Playback.AnimationId);
	const float Rate = GetRate(Playback);
	Playback.Duration = Clip != nullptr ? Clip->Duration : 0.0f;
	Playback.Position = KeepInAnimation(Playback.Position, Playback.Duration, Playback.bLoop);
	Playback.Events.clear();
	const float Seconds = DeltaSeconds * Rate;
	if (Clip != nullptr && Seconds != 0.0f)
	{
		Playback.Position =
			PlayOn(*Clip,
				   Playback.Position,
				   Seconds,
				   Playback.bLoop,
				   Playback.bJumped,
				   [&Playback](const FAnimationEvent& Event) { Playback.Events.push_back(Event.Name); });
		Playback.bJumped = false;
	}
	Playback.bFinished =
		Clip != nullptr && !Playback.bLoop &&
		(Playback.PlayRate < 0.0f ? Playback.Position <= 0.0f : Playback.Position >= Playback.Duration);
	Current.AnimationId = Playback.AnimationId;
	Current.Position = Playback.Position;
	Current.PlayRate = Rate;
	Current.bLoop = Playback.bLoop;
}

void FAnimationLibrary::AdvanceLayer(FAnimationLayerComponent& Layer, float DeltaSeconds) const
{
	const bool bWasHidden = Layer.Fade <= 0.0f;
	const float LastPosition = Layer.Current ? Layer.Current->Position : 0.0f;
	if (FindAnimation(Layer.AnimationId) != nullptr)
	{
		Advance(Layer, DeltaSeconds);
		if (bWasHidden)
		{
			// There is nothing to blend over from: the whole layer fades in.
			Layer.Previous.clear();
			Layer.Current->Weight = 1.0f;
		}
	}
	else
	{
		Layer.Events.clear();
		Layer.Duration = 0.0f;
		Layer.bFinished = false;
		if (Layer.Current)
		{
			// What it played goes on while it fades out. What comes next starts from its beginning.
			const FAnimationClip* Clip = FindAnimation(Layer.Current->AnimationId);
			Layer.Current->Position = KeepInAnimation(LastPosition + DeltaSeconds * Layer.Current->PlayRate,
													  Clip != nullptr ? Clip->Duration : 0.0f,
													  Layer.Current->bLoop);
			Layer.Position = Layer.Current->Position;
		}
	}
	const bool bShows = FindAnimation(Layer.AnimationId) != nullptr && !Layer.bFinished;
	const float Step = std::isfinite(Layer.BlendTime) && Layer.BlendTime > 0.0f ? DeltaSeconds / Layer.BlendTime : 1.0f;
	Layer.Fade = std::clamp(Layer.Fade + (bShows ? Step : -Step), 0.0f, 1.0f);
	if (Layer.Fade <= 0.0f && Layer.AnimationId == InvalidAnimationId)
	{
		Layer.Current.reset();
		Layer.Previous.clear();
		Layer.Position = 0.0f;
	}
}

void FAnimationLibrary::Update(FScene& Scene, float DeltaSeconds)
{
	FRegistry& Registry = Scene.GetRegistry();
	const FPlayerLayers Layers = FindLayers(Scene);
	Registry.ForEach<FAnimationPlayerComponent>(
		[&](FEntity Entity, FAnimationPlayerComponent& Player)
		{
			Advance(Player, DeltaSeconds);
			const bool bHasPose = BeginPose(Player, GatherMixed(Player));
			if (const auto Found = Layers.find(Entity); Found != Layers.end())
			{
				for (const FEntity LayerEntity : Found->second)
				{
					FAnimationLayerComponent& Layer = Registry.GetComponent<FAnimationLayerComponent>(LayerEntity);
					AdvanceLayer(Layer, DeltaSeconds);
					if (bHasPose)
					{
						ApplyLayer(Player.SkeletonId, Layer, GatherMixed(Layer), GetWeight(Layer) * Layer.Fade);
					}
				}
			}
			if (bHasPose)
			{
				EndPose(Player);
			}
		});
	ReportMissingBones(Scene);
}

void FAnimationLibrary::ReportMissingBones(const FScene& Scene)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const auto Report = [&](FEntity Entity, FEntity Player, const std::string& Bone, const char* Does)
	{
		const FSkeleton* Skeleton =
			Player.IsNull() ? nullptr : Registry.GetComponent<FAnimationPlayerComponent>(Player).Pose.Skeleton.get();
		if (Bone.empty() || (Skeleton != nullptr && Skeleton->FindBone(Bone) >= 0) ||
			!MissingBones.emplace(Skeleton, Bone).second)
		{
			return;
		}
		PP_LOG(Animation,
			   Warning,
			   "'%s' %s the bone '%s', %s",
			   Registry.GetComponent<FNameComponent>(Entity).Name.c_str(),
			   Does,
			   Bone.c_str(),
			   Skeleton != nullptr ? "which its model does not have"
								   : "but no entity above it has a skeleton (AnimationPlayer)");
	};
	Registry.ForEach<FBoneAttachmentComponent>(
		[&](FEntity Entity, const FBoneAttachmentComponent& Attachment)
		{ Report(Entity, Scene.FindAnimationPlayer(Scene.GetParent(Entity)), Attachment.Bone, "is attached to"); });
	Registry.ForEach<FAnimationLayerComponent>(
		[&](FEntity Entity, const FAnimationLayerComponent& Layer)
		{ Report(Entity, Scene.FindAnimationPlayer(Entity), Layer.Bone, "has an animation layer from"); });
}

void FAnimationLibrary::UpdatePoses(FScene& Scene)
{
	FRegistry& Registry = Scene.GetRegistry();
	const FPlayerLayers Layers = FindLayers(Scene);
	const auto Stand = [this](FAnimationPlayback& Playback)
	{
		const FAnimationClip* Clip = FindAnimation(Playback.AnimationId);
		Playback.Duration = Clip != nullptr ? Clip->Duration : 0.0f;
		FAnimationLayer Layer;
		Layer.AnimationId = Playback.AnimationId;
		Layer.Position = KeepInAnimation(Playback.Position, Playback.Duration, Playback.bLoop);
		MixedLayers.assign(1, Layer);
		return std::span<const FAnimationLayer>(MixedLayers);
	};
	Registry.ForEach<FAnimationPlayerComponent>(
		[&](FEntity Entity, FAnimationPlayerComponent& Player)
		{
			if (!BeginPose(Player, Stand(Player)))
			{
				return;
			}
			if (const auto Found = Layers.find(Entity); Found != Layers.end())
			{
				for (const FEntity LayerEntity : Found->second)
				{
					FAnimationLayerComponent& Layer = Registry.GetComponent<FAnimationLayerComponent>(LayerEntity);
					const std::span<const FAnimationLayer> Mixed = Stand(Layer);
					ApplyLayer(Player.SkeletonId,
							   Layer,
							   Mixed,
							   FindAnimation(Layer.AnimationId) != nullptr ? GetWeight(Layer) : 0.0f);
				}
			}
			EndPose(Player);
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
