#pragma once

#include "Core/Project.h"
#include "Core/System.h"

#include <memory>
#include <string>

class FAnimationLibrary;
class FAssetManager;
class FAudioEngine;
class FGameplayHost;
class FInputState;
class FLevelLoader;
class FRenderer;
class FSaveGameStore;
class FScriptHost;
class FTypeRegistry;
class INavigationSystem;
class IPhysicsWorld;

/** Has a renderer draw as a project's settings say (Project.json's "Rendering"): in its game and in the editor alike.
 */
void ApplyRenderingSettings(FRenderer& Renderer, const FProjectRendering& Settings);

/**
 * Makes what finds ways through a scene, over ground made of its colliders, whose meshes Renderer has (null for
 * none). It uses the computer's processors to make a nav mesh. Null in a build without the navigation module.
 */
std::unique_ptr<INavigationSystem> MakeNavigationSystem(const FRenderer* Renderer);

/** Makes a physics world for a scene whose meshes Renderer has. Null in a build without the physics module. */
std::unique_ptr<IPhysicsWorld> MakePhysicsWorld(const FRenderer* Renderer);

/** What a play session runs with. All of it outlives the session. */
struct FGameSessionDesc
{
	/** The scene's component types and the project's assets, for the C++ code. */
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	/**
	 * Reads scenes in the background, for LevelStreaming components and the game's code. Whoever drives the loop has
	 * it. Null for a session without.
	 */
	FLevelLoader* Levels = nullptr;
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
	/** Where the game's code saves the player's progress; null for nowhere. */
	const FSaveGameStore* SaveGames = nullptr;
	/** The project's classes and input mappings for the C++ code (Project.json's GameInstance, GameMode and Input). */
	std::string GameInstance;
	std::string GameMode;
	FProjectInput PlayerInput;
	/** The game's C# scripts; null for none. */
	FScriptHost* Scripts = nullptr;
};

/**
 * Adds one play session's systems to Loop, in the order they run: the scenes that are streamed into this one, physics
 * (a new world, when the build has the physics module), the nav mesh, the audio engine, the input (FGameInputSystem),
 * the game's C++ code and its C# scripts, which use them, and the animations and particles, which show what those did
 * in the same frame. The editor's play mode and exported games (FGame) both call it, so a game plays the same in each.
 *
 * The audio engine is reset when the session starts, so sources that play on start play again, and when it ends, to
 * silence them. The systems of the game's code are destroyed first (FEngineLoop destroys systems newest first), so
 * every EndPlay and OnDestroy runs while physics and audio still exist.
 *
 * A game goes on in another scene when its code asks for one: FEngineLoop::EndScene ends these systems, and this adds
 * them again for the next scene, with the same description. What the two share is what the description names, the
 * game's C++ game instance and the static members of its C# classes. Tell the loop the scene's path before.
 */
void AddGameSessionSystems(FScene& Scene, FEngineLoop& Loop, const FGameSessionDesc& Desc);
