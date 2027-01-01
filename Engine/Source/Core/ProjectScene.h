#pragma once

#include "Core/LevelLoader.h"

#include <string_view>

class FAssetManager;
class FEngineLoop;
class FScene;
class FTypeRegistry;

/**
 * Asks whoever drives the loop to play a scene of the project next (FEngineLoop::RequestScene), named by its path in
 * the project, such as "Scenes/Level2.scene.json". For the game's own code, so that a wrong path is reported where it
 * was given: false, after logging why under LogCategory (a literal), if it is not a path inside the project or there is
 * no such file, or while the scene is being changed.
 */
bool RequestProjectScene(FEngineLoop& Loop,
						 const FAssetManager& Assets,
						 std::string_view Reference,
						 const char* LogCategory);

/**
 * The same for the scene that plays, which has a path only if it was saved once: it starts anew. False, after logging
 * why, while the scene is being changed.
 */
bool RequestSceneRestart(FEngineLoop& Loop, const char* LogCategory);

/**
 * Loads the scene of the project that Change names into Scene, which must be empty: from the document in Change, or
 * from its file if that has none. Problems are logged under LogCategory (a literal); false if there is no scene to
 * play.
 */
bool LoadProjectScene(FScene& Scene,
					  const FLevelChange& Change,
					  const FTypeRegistry& Types,
					  FAssetManager& Assets,
					  const char* LogCategory);
