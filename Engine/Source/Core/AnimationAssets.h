#pragma once

#include "Core/Animation.h"
#include "Core/AssetManager.h"

#include <string>
#include <vector>

/**
 * Connects an asset manager to an animation library, which must outlive the asset manager's use of it:
 *
 * - a skeleton is a model file ("Models/Hero.fbx");
 * - an animation is one of a file by its name there ("Models/Hero.fbx#Walk"), or a file's first one
 *   ("Animations/Walk.fbx"), as most files with an animation each have only one. Its events are those in the file
 *   beside the model's (LoadAnimationEvents).
 */
void RegisterAnimationAssets(FAssetManager& Assets, FAnimationLibrary& Library);

/**
 * Gives a loaded animation other events, and saves them beside its model file (SaveAnimationEvents), leaving those of
 * the file's other animations as they are. Returns false with the reason, changing nothing, if it cannot.
 */
bool SaveAnimationEventsOf(const FAssetManager& Assets,
						   FAnimationLibrary& Library,
						   FAnimationId Id,
						   const std::vector<FAnimationEvent>& Events,
						   std::string& OutError);
