#pragma once

#include "Core/AssetManager.h"
#include "Graphics/Renderer.h"

/**
 * Connects an asset manager to a renderer:
 *
 * - Texture files (PNG, JPEG, BMP, TGA) load as sRGB colour textures with mips.
 * - Environment files (Radiance .hdr, or 8-bit panoramas converted to linear) load as image based lighting.
 * - Built-in meshes are created and registered: "builtin:Cube" (1 m), "builtin:Sphere" (0.5 m radius) and
 *   "builtin:Plane" (1 m square, facing +Y). They match the default collider sizes, so scaling an entity scales both.
 *
 * Mesh files have no loader until model import exists. The renderer must outlive the asset manager's use of it.
 */
void RegisterRendererAssets(FAssetManager& Assets, FRenderer& Renderer);
