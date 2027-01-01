#pragma once

#include "Core/Json.h"
#include "Core/MeshImport.h"
#include "Core/Reflection.h"
#include "Core/SceneSerializer.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * The prefab document (FSceneSerializer's format) a model in the project instantiates as:
 *
 * - a root entity named after the file ("Ship" for "Models/Ship.fbx"), at the origin;
 * - below it an entity per node of the model, with the node's name ("Node" if it has none) and transform, in the
 *   model's hierarchy;
 * - a MeshRenderer per part: on its node's entity when the node has one part, otherwise on a child entity per part,
 *   named after its material. Its Mesh is the part ("Models/Ship.fbx#Hull"); BaseColor, Metallic, Roughness and the
 *   emissive colour (when there is one), AlphaMode and DoubleSided are its material's, and so are its textures (base
 *   colour, metallic, roughness, normal, occlusion and emissive maps). Each texture is the file the model names,
 * relative to the model's folder, when FileExists says it is there (so a file put there replaces an embedded image),
 * else the image inside the model when it carries one ("Models/Ship.fbx#Wood.png"), else the file of that name beside
 * the model when that exists, else the first of the two files that is a path inside the project (so loading the prefab
 * warns that it is missing).
 *
 * A model that can move (FModelData::IsAnimated) has an AnimationPlayer on its root instead of an entity per node, with
 * its bones and its first animation, if it has any, which plays. Below the root is an entity per part: skinned ones
 * follow the bones by themselves, and others have a BoneAttachment to their node.
 *
 * ModelReference is the model's project relative path, as FAssetManager::NormalizeReference writes it.
 */
FJson MakeModelPrefab(const FModelData& Model,
					  std::string_view ModelReference,
					  const std::function<bool(std::string_view Reference)>& FileExists);

/** True for the names that editors give prefab files: those that end in ".prefab.json". */
bool IsPrefabFileName(std::string_view Name);

/** What reading a prefab document gave. */
struct FPrefabDocumentResult
{
	std::optional<FJson> Document;
	/** Why there is no document. */
	std::string Error;
	/** Problems that did not stop the model import (see ImportModelFromMemory). */
	std::vector<std::string> Warnings;
};

/**
 * The document instantiating a file adds to a scene: a prefab or scene file's own, or for a model file (see
 * IsModelFileName) MakeModelPrefab's. Models must be inside the project, since their meshes are referenced by project
 * paths; they reach their material library and textures only inside the project too.
 */
FPrefabDocumentResult LoadPrefabDocument(const std::filesystem::path& ProjectRoot, const std::filesystem::path& File);

/**
 * The document that adds an instance of a prefab file to a scene, linked to it (FSceneSerializer) and standing where
 * the prefab does. Nothing if the file is no prefab of Prefabs' project: a model, a document with several entities at
 * its root, or outside of it.
 */
std::optional<FJson>
MakeInstanceDocument(const FTypeRegistry& Types, FPrefabLibrary& Prefabs, const std::filesystem::path& File);
