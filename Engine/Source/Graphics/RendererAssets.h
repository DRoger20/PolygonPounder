#pragma once

#include "Core/AssetManager.h"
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
 * - A built-in texture for particles is created and registered: "builtin:Smoke" (MakeSmokePuffs).
 *
 * Files can be read on any thread (FAssetManager::SetReader), with all that takes long: decoding images, making their
 * mip maps and making meshes simpler. The renderer must outlive the asset manager's use of it.
 */
void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer);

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
