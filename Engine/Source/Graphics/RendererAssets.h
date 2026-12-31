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
 *   Why a file failed and what an import skipped are logged as warnings.
 * - Built-in meshes are created and registered: "builtin:Cube" (1 m), "builtin:Sphere" (0.5 m radius) and
 *   "builtin:Plane" (1 m square, facing +Y). They match the default collider sizes, so scaling an entity scales both.
 * - A built-in texture for particles is created and registered: "builtin:Smoke" (MakeSmokePuffs).
 *
 * The renderer must outlive the asset manager's use of it.
 */
void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer);
