#pragma once

#include "Core/Skeleton.h"

#include <glm/gtc/quaternion.hpp>
#include <ufbx.h>

#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

/**
 * What the importers of meshes and of animations share: reading a file with ufbx, and its nodes. Private to Core: this
 * is the only header that shows ufbx.
 */

struct FModelSceneDeleter
{
	void operator()(ufbx_scene* Scene) const { ufbx_free_scene(Scene); }
};
using FModelScenePtr = std::unique_ptr<ufbx_scene, FModelSceneDeleter>;

struct FModelSceneOptions
{
	/** An OBJ file's material library (.mtl), or null. */
	const std::vector<uint8>* MaterialLibrary = nullptr;
	/** Read the images inside the file. */
	bool bTextures = false;
	/**
	 * Read the animations. They can add nodes to the scene (see GetModelNodes), so imports that have to agree about the
	 * nodes all read them.
	 */
	bool bAnimations = false;
};

/** The file format for a file name's extension, or UFBX_FILE_FORMAT_UNKNOWN. */
ufbx_file_format GetModelFileFormat(std::string_view FileName);

/**
 * Loads a model with the engine's settings: metres, +Y up, the conversion applied to the geometry and the transforms
 * (so no node carries it), and FBX's unusual scale inheritance turned into ordinary transforms.
 */
FModelScenePtr LoadModelScene(const uint8* Data,
							  size_t Size,
							  std::string_view FileName,
							  const FModelSceneOptions& Options,
							  std::string& OutError);

/** Adds what ufbx had to say about the file, as "<Name>: <warning>". */
void AddModelSceneWarnings(const ufbx_scene& Scene, const std::string& Name, std::vector<std::string>& OutWarnings);

/**
 * The nodes below the file's root, parents first and children in the file's order. A node whose scale its children do
 * not inherit may be two here: ufbx then adds a child that has the scale (ufbx_node::is_scale_helper).
 */
std::vector<const ufbx_node*> GetModelNodes(const ufbx_scene& Scene);

/** The bones of a model, one for each of its nodes, in the same order (see FSkeleton). */
FSkeleton MakeModelSkeleton(const std::vector<const ufbx_node*>& Nodes);

/** An animation of a model. */
struct FModelSceneAnimation
{
	/** Unique among the file's animations, with " (2)" and so on added to repeated names. */
	std::string Name;
	const ufbx_anim_stack* Stack = nullptr;
};

/**
 * The file's animations that move its nodes. Those that hold every node still are left out, unless the model has bones:
 * then they are poses, while programs write such animations for models that are not animated at all.
 */
std::vector<FModelSceneAnimation> GetModelAnimations(const ufbx_scene& Scene);

glm::vec3 ToVec3(const ufbx_vec3& Value);
glm::quat ToQuat(const ufbx_quat& Value);
glm::mat4 ToMat4(const ufbx_matrix& Value);
std::string ToString(const ufbx_string& Text);

/** Adds a name to Names and returns it, with " (2)", " (3)" and so on when it is taken. */
std::string AddUniqueName(const std::string& Name, std::unordered_set<std::string>& Names);
