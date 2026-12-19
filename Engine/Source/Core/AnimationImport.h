#pragma once

#include "Core/Animation.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** A model file's bones and animations, in metres with +Y up. */
struct FAnimationData
{
	/** The same as FModelData::Skeleton: one bone for each node of the file. */
	FSkeleton Skeleton;
	/** In the file's order, with the names in FModelData::Animations. */
	std::vector<FAnimationClip> Animations;

	/** The animation with this name, or nullptr. */
	const FAnimationClip* FindAnimation(std::string_view Name) const;
};

struct FAnimationImportResult
{
	std::optional<FAnimationData> Data;
	std::string Error;
	std::vector<std::string> Warnings;
};

/**
 * Reads the bones and animations of an FBX file (see ImportMeshFromMemory for names and conversions). The file needs no
 * meshes: many programs and libraries keep a character in one file and each of its animations in another, with only the
 * bones.
 *
 * Every way FBX can move a node, such as layers, curves and rotation orders, becomes keys that go straight from one to
 * the next. An animation that holds all nodes still counts only in a model with bones, as a pose. Times start at 0.
 */
FAnimationImportResult ImportAnimationsFromMemory(const uint8* Data, size_t Size, std::string_view FileName);
