#pragma once

#include "Core/Animation.h"
#include "Core/AssetManager.h"

/**
 * Connects an asset manager to an animation library, which must outlive the asset manager's use of it:
 *
 * - a skeleton is a model file ("Models/Hero.fbx");
 * - an animation is one of a file by its name there ("Models/Hero.fbx#Walk"), or a file's first one
 *   ("Animations/Walk.fbx"), as most files with an animation each have only one.
 */
void RegisterAnimationAssets(FAssetManager& Assets, FAnimationLibrary& Library);
