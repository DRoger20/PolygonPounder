#pragma once

#include "Core/Project.h"
#include "Core/System.h"

#include <string>

class FAnimationLibrary;
class FAssetManager;
class FAudioEngine;
class FGameplayHost;
class FInputState;
class FRenderer;
class FScriptHost;
class FTypeRegistry;

/** What a play session runs with. All of it outlives the session. */
struct FGameSessionDesc
{
	/** The scene's component types and the project's assets, for the C++ code. */
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	/** Its meshes give colliders their shapes. */
	const FRenderer* Renderer = nullptr;
	/** The skeletons and animations that the assets load into; null for a game where nothing is animated. */
	FAnimationLibrary* Animations = nullptr;
	/** The keyboard and mouse, for the user interface's buttons and the game's code; null for none. */
	const FInputState* Input = nullptr;
	/** Null for silence. */
	FAudioEngine* Audio = nullptr;
	/** The game's C++ code. */
	FGameplayHost* Gameplay = nullptr;
	/** The project's game mode class and input mappings, for the C++ code (Project.json's GameMode and Input). */
	std::string GameMode;
	FProjectInput PlayerInput;
	/** The game's C# scripts; null for none. */
	FScriptHost* Scripts = nullptr;
};

/**
 * Adds one play session's systems to Loop, in the order they run: physics (a new world, when the build has the physics
 * module), the audio engine, the input (FGameInputSystem), the game's C++ code and its C# scripts, which use them, and
 * the animations, which show what those did in the same frame. The editor's play mode and exported games (FGame) both
 * call it, so a game plays the same in each.
 *
 * The audio engine is reset when the session starts, so sources that play on start play again, and when it ends, to
 * silence them. The systems of the game's code are destroyed first (FEngineLoop destroys systems newest first), so
 * every EndPlay and OnDestroy runs while physics and audio still exist.
 */
void AddGameSessionSystems(FScene& Scene, FEngineLoop& Loop, const FGameSessionDesc& Desc);
