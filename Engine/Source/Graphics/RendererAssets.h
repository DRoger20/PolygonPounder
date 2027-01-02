#pragma once

#include "Core/AssetManager.h"
#include "Core/Material.h"
#include "Graphics/Renderer.h"

/**
 * Connects an asset manager to a renderer:
 *
 * - Texture files (PNG, JPEG, BMP, TGA) load as sRGB colour textures with mips, and so do the images inside a model
 *   file ("Models/Ship.fbx#Wood.png", FModelData::Textures).
 * - Font files (TTF, OTF) load for the texts of the user interface; why one failed is logged.
 * - Environment files (Radiance .hdr, or 8-bit panoramas converted to linear) load as image based lighting.
 * - Model files (FBX, OBJ) load as meshes: all of a file's meshes as one, in metres with +Y up (ImportMeshFromMemory,
 *   Core/MeshImport.h), or one part of the model ("Models/Ship.fbx#Hull", ImportModelFromMemory) in its node's space.
 *   Why a file failed and what an import skipped are logged as warnings. Meshes of many triangles get simpler versions
 *   for when they are far away (AddSimplerLevels).
 * - Built-in meshes are created and registered: "builtin:Cube" (1 m), "builtin:Sphere" (0.5 m radius) and
 *   "builtin:Plane" (1 m square, facing +Y). They match the default collider sizes, so scaling an entity scales both.
 * - Materials (.material) load with what Materials gives of their graphs, by default what the editor has compiled into
 *   the project (MakeCompiledMaterialSource). One that cannot be used is logged and loads all the same, so that scenes
 *   keep their references to it; its meshes have a colour that nobody overlooks.
 * - A built-in texture for particles is created and registered: "builtin:Smoke" (MakeSmokePuffs).
 *
 * Files can be read on any thread (FAssetManager::SetReader), with all that takes long: decoding images, making their
 * mip maps and making meshes simpler. The renderer must outlive the asset manager's use of it.
 */
void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer, FMaterialShaderSource Materials = {});

/** The textures of a material by their ids, loaded where they are not: what FRenderer::CreateMaterial takes. */
std::vector<FTextureId> LoadMaterialTextures(FAssetManager& Assets, const FMaterialInstance& Material);

/** Makes a material anew from its files, which have changed, for all meshes that have it. False if there is no such
 * one. */
bool ReloadMaterial(FAssetManager& Assets,
					FRenderer& Renderer,
					std::string_view Reference,
					const FMaterialShaderSource& Materials);

/**
 * What takes the meshes and images that were read from files: each function is called on the thread that read the file,
 * to get ready what it was given, and returns what gives that an id later.
 */
struct FMeshAndTextureTarget
{
	std::function<FAssetFinisher(FMeshData Mesh)> TakeMesh;
	std::function<FAssetFinisher(FImageData Image)> TakeTexture;
};

/**
 * The part of RegisterRendererAssets that is about meshes and textures, the built-in ones too, for whoever reads them
 * without a renderer, such as on another thread.
 */
void RegisterMeshAndTextureAssets(FAssetManager& Assets, const FMeshAndTextureTarget& Target);

/**
 * The same for materials, which Create gives an id, on the thread that the asset manager is on. Textures are ids of the
 * asset manager's.
 */
void RegisterMaterialAssets(
	FAssetManager& Assets,
	FMaterialShaderSource Materials,
	std::function<FMaterialId(const FMaterialInstance& Material, std::span<const FTextureId> Textures)> Create);
