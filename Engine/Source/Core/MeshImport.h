#pragma once

#include "Core/Components.h"
#include "Core/MeshData.h"
#include "Core/Skeleton.h"

#include <glm/gtc/quaternion.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** What reading a model file into one mesh gave. */
struct FMeshImportResult
{
	/** The file's meshes as one, when it could be read; empty otherwise. */
	std::optional<FMeshData> Mesh;
	/** Why the file could not be read, when Mesh is empty. */
	std::string Error;
	/** Problems that did not stop the import, such as skipped faces. */
	std::vector<std::string> Warnings;
};

/**
 * Reads a model file, FBX (binary or ASCII) or Wavefront OBJ, into one triangle mesh in engine space: every mesh in
 * the file, placed by its node's transform, converted to metres with +Y up (FBX files say how they are set up; OBJ
 * files are taken to be in metres with +Y up, as most tools write them). Faces are triangulated, missing normals are
 * computed, texture coordinates are flipped to the engine's top row first convention (missing ones are zero),
 * tangents are computed from them (FMeshData::ComputeTangents), and mirrored parts keep their faces pointing outwards.
 * Points and lines are skipped with a warning.
 *
 * FileName names the data in messages and picks the format by its extension (".fbx" or ".obj", in any case). The
 * import fails for other extensions, unreadable data and files without any triangle. Files the model refers to (an
 * OBJ's .mtl, FBX textures) are never opened: model files may come from anywhere.
 */
FMeshImportResult ImportMeshFromMemory(const uint8* Data, size_t Size, std::string_view FileName);

/** Reads a model file from disk (see ImportMeshFromMemory). */
FMeshImportResult ImportMeshFromFile(const std::filesystem::path& File);

/** True for the file names ImportMeshFromMemory and ImportModelFromMemory read (".fbx", ".obj", in any case). */
bool IsModelFileName(std::string_view FileName);

/** An image a model file carries inside it, as FBX files with embedded media do. */
struct FModelTexture
{
	/**
	 * Unique among the model's textures, the part of a texture reference ("Models/Ship.fbx#Wood.png"): the name of
	 * the image file it was made from, without folders, else the texture's own name, else "Texture". Repeated names
	 * get " (2)", " (3)" and so on, in the file's order.
	 */
	std::string Name;
	/** The image file's bytes (PNG, JPEG and so on), not decoded or checked: see LoadImageFromMemory. */
	std::vector<uint8> Data;
};

/** Where a material's texture comes from: a file the model names, an image inside the model, both, or neither. */
struct FModelTextureSource
{
	/** The file as the model names it (forward slashes), or empty. */
	std::string File;
	/** Index in FModelData::Textures, or -1 when the model does not carry the image. */
	int32 Embedded = -1;

	bool IsSet() const { return !File.empty() || Embedded >= 0; }
};

/**
 * A material of a model, as the engine's mesh renderer takes it (see FMeshRendererComponent). Each value is the
 * factor its texture multiplies: a texture replaces an FBX file's value (so the factor is 1), and multiplies an OBJ
 * file's, as the MTL format says.
 *
 * Model files do not say which channel a map is in. An image used for one of the metallic, roughness and occlusion
 * maps is read from red. One used for several holds them in the channels glTF and "ORM" textures have them in:
 * occlusion red, roughness green, metalness blue (in a grey image, all channels are the same anyway).
 */
struct FModelMaterial
{
	std::string Name;
	glm::vec4 BaseColor{1.0f};
	FModelTextureSource BaseColorTexture;
	float Metallic = 0.0f;
	FModelTextureSource MetallicTexture;
	ETextureChannel MetallicChannel = ETextureChannel::Red;
	float Roughness = 1.0f;
	/** Not set for glossiness maps, which the engine does not read. */
	FModelTextureSource RoughnessTexture;
	ETextureChannel RoughnessChannel = ETextureChannel::Red;
	FModelTextureSource NormalTexture;
	FModelTextureSource OcclusionTexture;
	ETextureChannel OcclusionChannel = ETextureChannel::Red;
	/** 0 to 1; brighter emission is in EmissiveIntensity. */
	glm::vec3 EmissiveColor{0.0f};
	float EmissiveIntensity = 1.0f;
	FModelTextureSource EmissiveTexture;
	/**
	 * Blend when the material is see-through (BaseColor's alpha is below 1), Cutout when its opacity map is the base
	 * colour's image (whose alpha then says where the holes are), and Opaque otherwise.
	 */
	EAlphaMode AlphaMode = EAlphaMode::Opaque;
	bool bDoubleSided = false;
};

/** A node of a model's hierarchy: a transform, with the parts drawn at it. */
struct FModelNode
{
	std::string Name;
	/** Index of the parent in FModelData::Nodes, always smaller than the node's own; -1 at the top. */
	int32 Parent = -1;
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};
};

/** The triangles of one node drawn with one material. */
struct FModelPart
{
	/**
	 * Unique within the model, the part of a mesh reference ("Models/Ship.fbx#Hull"): the node's name, followed by
	 * "/" and the material slot ("Hull/1") when the node's mesh has several materials. Repeated names get " (2)",
	 * " (3)" and so on, in node order. Unnamed nodes are "Node".
	 */
	std::string Name;
	/** Index in FModelData::Nodes. */
	int32 Node = 0;
	/** Index in FModelData::Materials, or -1 when the mesh has none. */
	int32 Material = -1;
	/** In the node's space, or in the model's when it is skinned. */
	FMeshData Mesh;
};

/** A model file's hierarchy, meshes, materials and embedded textures, in metres with +Y up. */
struct FModelData
{
	/** Parents before their children, children in the file's order. */
	std::vector<FModelNode> Nodes;
	std::vector<FModelPart> Parts;
	std::vector<FModelMaterial> Materials;
	/** Every image inside the file, whether a material uses it or not. Equal images are listed once. */
	std::vector<FModelTexture> Textures;
	/** A bone for each of Nodes, in the same order. */
	FSkeleton Skeleton;
	/** The names of the model's animations, which ImportAnimationsFromMemory reads. */
	std::vector<std::string> Animations;

	/** True for a model that can move: it has skinned parts or animations. */
	bool IsAnimated() const;

	/** The part with this name, or nullptr. */
	const FModelPart* FindPart(std::string_view Name) const;

	/** The embedded texture with this name, or nullptr. */
	const FModelTexture* FindTexture(std::string_view Name) const;
};

/** What reading a model file's parts gave. */
struct FModelImportResult
{
	std::optional<FModelData> Model;
	std::string Error;
	std::vector<std::string> Warnings;
};

/**
 * Reads a file the model refers to, by its path relative to the model's folder (forward slashes), or returns
 * nullopt. Whoever reads decides which files a model may reach.
 */
using FModelFileReader = std::function<std::optional<std::vector<uint8>>(std::string_view Path)>;

/**
 * Reads a model file (see ImportMeshFromMemory for formats, conversions and failures) keeping its structure: every
 * node below the file's root with its transform, the parts drawn at each node (one per material the node's mesh
 * uses), their materials, and the images the file carries. The names of parts and textures do not depend on
 * ReadFile, so they always match between imports.
 *
 * Parts that the file binds to bones are skinned (FMeshData::SkinWeights). Each vertex keeps the four bones it follows
 * most, and what the file binds to none follows the part's own node, as the rest of the model's nodes would carry it.
 *
 * An OBJ file's materials come from its material library (its "mtllib" file, else the .mtl file of the same name),
 * read through ReadFile; without one, materials are named but keep the default values.
 */
FModelImportResult
ImportModelFromMemory(const uint8* Data, size_t Size, std::string_view FileName, const FModelFileReader& ReadFile = {});
