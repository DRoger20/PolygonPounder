#include "Core/AnimationImport.h"

#include "Core/ModelScene.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace
{
struct FBakedAnimationDeleter
{
	void operator()(ufbx_baked_anim* Animation) const { ufbx_free_baked_anim(Animation); }
};
using FBakedAnimationPtr = std::unique_ptr<ufbx_baked_anim, FBakedAnimationDeleter>;

glm::vec3 ToValue(const ufbx_vec3& Value)
{
	return ToVec3(Value);
}

glm::quat ToValue(const ufbx_quat& Value)
{
	return ToQuat(Value);
}

bool IsFinite(const glm::vec3& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

bool IsFinite(const glm::quat& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z) && std::isfinite(Value.w);
}

template <typename T, typename TSource>
std::vector<TAnimationKey<T>> ToKeys(const TSource& Source, double Start)
{
	std::vector<TAnimationKey<T>> Keys;
	Keys.reserve(Source.count);
	for (size_t Index = 0; Index < Source.count; ++Index)
	{
		const TAnimationKey<T> Key{static_cast<float>(Source.data[Index].time - Start),
								   ToValue(Source.data[Index].value)};
		// In order also after rounding, as SampleKeys needs them.
		if (std::isfinite(Key.Time) && IsFinite(Key.Value) && (Keys.empty() || Key.Time >= Keys.back().Time))
		{
			Keys.push_back(Key);
		}
	}
	return Keys;
}
} // namespace

const FAnimationClip* FAnimationData::FindAnimation(std::string_view Name) const
{
	const auto Found = std::find_if(
		Animations.begin(), Animations.end(), [Name](const FAnimationClip& Clip) { return Clip.Name == Name; });
	return Found != Animations.end() ? &*Found : nullptr;
}

FAnimationImportResult ImportAnimationsFromMemory(const uint8* Data, size_t Size, std::string_view FileName)
{
	FAnimationImportResult Result;
	const std::string Name(FileName);
	if (GetModelFileFormat(FileName) == UFBX_FILE_FORMAT_OBJ)
	{
		Result.Error = "'" + Name + "' is an OBJ file, which have no bones or animations: FBX files do";
		return Result;
	}
	FModelSceneOptions Options;
	Options.bAnimations = true;
	const FModelScenePtr Scene = LoadModelScene(Data, Size, FileName, Options, Result.Error);
	if (!Scene)
	{
		return Result;
	}
	AddModelSceneWarnings(*Scene, Name, Result.Warnings);

	FAnimationData Read;
	const std::vector<const ufbx_node*> Nodes = GetModelNodes(*Scene);
	Read.Skeleton = MakeModelSkeleton(Nodes);
	for (const FModelSceneAnimation& Animation : GetModelAnimations(*Scene))
	{
		ufbx_bake_opts BakeOptions{};
		BakeOptions.key_reduction_enabled = true;
		BakeOptions.key_reduction_rotation = true;
		ufbx_error Error{};
		const FBakedAnimationPtr Baked(ufbx_bake_anim(Scene.get(), Animation.Stack->anim, &BakeOptions, &Error));
		FAnimationClip Clip;
		Clip.Name = Animation.Name;
		if (!Baked)
		{
			Result.Warnings.push_back(Name + ": cannot read its animation '" + Animation.Name +
									  "': " + ToString(Error.description));
			Read.Animations.push_back(std::move(Clip));
			continue;
		}
		// Files that do not say when an animation starts and ends mean all of its keys.
		const bool bHasTimes = Baked->playback_duration > 0.0;
		const double Start = bHasTimes ? Baked->playback_time_begin : Baked->key_time_min;
		const double Duration =
			bHasTimes ? Baked->playback_duration : std::max(Baked->key_time_max - Baked->key_time_min, 0.0);
		Clip.Duration = std::isfinite(Duration) ? static_cast<float>(Duration) : 0.0f;
		for (size_t Bone = 0; Bone < Nodes.size(); ++Bone)
		{
			const ufbx_baked_node* Source = ufbx_find_baked_node_by_typed_id(Baked.get(), Nodes[Bone]->typed_id);
			if (Source == nullptr)
			{
				continue;
			}
			FAnimationTrack Track;
			Track.Bone = Read.Skeleton.GetBones()[Bone].Name;
			Track.Positions = ToKeys<glm::vec3>(Source->translation_keys, Start);
			Track.Rotations = ToKeys<glm::quat>(Source->rotation_keys, Start);
			Track.Scales = ToKeys<glm::vec3>(Source->scale_keys, Start);
			Clip.Tracks.push_back(std::move(Track));
		}
		Read.Animations.push_back(std::move(Clip));
	}
	Result.Data = std::move(Read);
	return Result;
}
