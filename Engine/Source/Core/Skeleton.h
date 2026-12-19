#pragma once

#include "Core/Components.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/** One bone of a skeleton. */
struct FSkeletonBone
{
	std::string Name;
	/** Index of the bone it hangs from, always smaller than its own; -1 at the top. */
	int32 Parent = -1;
	/** Where it is without an animation, in its parent's space. */
	FTransformComponent Rest;
};

/**
 * The bones that a model's skinned meshes follow, and that animations move. They are all the nodes of the model's file,
 * so that its solid parts can move with an animation too, and everything in it can be attached to
 * (FBoneAttachmentComponent).
 *
 * Meshes, animations and attachments know bones by name. So an animation plays on every skeleton with bones of the
 * names it moves, whichever file it is from.
 */
class FSkeleton
{
public:
	FSkeleton() = default;
	/** Parents come before the bones that hang from them (checked). Of bones with the same name, the first is found. */
	explicit FSkeleton(std::vector<FSkeletonBone> InBones);

	const std::vector<FSkeletonBone>& GetBones() const { return Bones; }

	/** The index of a bone, or -1. */
	int32 FindBone(std::string_view Name) const;

private:
	struct FNameHash
	{
		using is_transparent = void;
		size_t operator()(std::string_view Name) const { return std::hash<std::string_view>{}(Name); }
	};

	std::vector<FSkeletonBone> Bones;
	std::unordered_map<std::string, int32, FNameHash, std::equal_to<>> IndexByName;
};
