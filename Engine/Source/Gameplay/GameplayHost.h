#pragma once

#include "Core/PrefabSpawner.h"
#include "Core/System.h"
#include "Gameplay/BlueprintClass.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/World.h"

#include <filesystem>
#include <functional>
#include <memory>

class FAssetManager;
class FGameModule;
class FInputState;
class FLevelLoader;
class FSaveGameStore;
class FTypeRegistry;
class FWidgetInput;
class IAudioEngine;
class FLandscapeLibrary;
class INavigationSystem;
class IPhysicsWorld;

/**
 * Holds a game's C++ code and its Blueprints for a program that runs it: the loaded game module and the classes there
 * are. It outlives the sessions (FGameplaySessionSystem) in which the code runs.
 */
class FGameplayHost
{
public:
	/**
	 * With bReloads, modules are loaded from copies, so that a build can replace the file while the program runs, as
	 * the editor needs it.
	 */
	explicit FGameplayHost(bool bInReloads);
	~FGameplayHost();

	FGameplayHost(const FGameplayHost&) = delete;
	FGameplayHost& operator=(const FGameplayHost&) = delete;

	/**
	 * Loads the game's module, in place of the one it has. False, after logging why, if it cannot be loaded; the one it
	 * has then stays. Not while a world plays (checked): its objects run the module's code.
	 */
	bool LoadModule(const std::filesystem::path& File);
	bool IsModuleLoaded() const { return Module != nullptr; }

	/**
	 * Reads the project's Blueprints, in place of those it has, whose classes are in GetClasses from then on. What is
	 * wrong with one is logged, and is in GetBlueprints. The registry and the assets must live longer than the host's
	 * use of them. Not while a world plays (checked).
	 */
	void LoadBlueprints(const std::filesystem::path& ProjectRoot, const FTypeRegistry& Types, FAssetManager& Assets);
	const FBlueprintLibrary& GetBlueprints() const { return Blueprints; }

	const FClassRegistry& GetClasses() const { return Classes; }

	/** The world of the session that runs, or null. */
	UWorld* GetWorld() const { return World; }

private:
	friend class FGameplaySessionSystem;

	bool bReloads;
	FClassRegistry Classes;
	std::unique_ptr<FGameModule> Module;
	/** Their classes can derive from the module's, so they are made again with it. */
	FBlueprintLibrary Blueprints;
	/** Loads the Blueprints again; null before they have been. */
	std::function<void()> MakeBlueprints;
	/** From the game's first session to the one that no other follows. */
	std::unique_ptr<UGameInstance> GameInstance;
	UWorld* World = nullptr;
};

/** What a session gives the game's code to work with; all of it must outlive the session. */
struct FGameplaySessionDesc
{
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	IPhysicsWorld* Physics = nullptr;
	/** Finds the ways of AI controllers' pawns; null for a game without. */
	INavigationSystem* Navigation = nullptr;
	/** The ground of the scene's landscapes; null for a game without. */
	const FLandscapeLibrary* Landscapes = nullptr;
	IAudioEngine* Audio = nullptr;
	const FInputState* Input = nullptr;
	const FWidgetInput* WidgetInput = nullptr;
	/** Where the game's progress is saved; null for nowhere. */
	const FSaveGameStore* SaveGames = nullptr;
	/**
	 * The loop it runs in, which UWorld::QuitGame asks to quit, OpenLevel to play another scene, SetGamePaused to
	 * pause, and the player's controller to capture the mouse. It knows the scene's path too.
	 */
	FEngineLoop* Loop = nullptr;
	/** Reads levels in the background; null for a game that cannot. */
	FLevelLoader* Levels = nullptr;
	/** The project's class that lasts from the game's first scene to its last (UGameInstance); empty for a plain one.
	 */
	std::string GameInstance;
	/** The project's game mode class and input mappings (see FWorldDesc). */
	std::string GameMode;
	FProjectInput PlayerInput;
};

/**
 * Runs the game's C++ code for one session of a scene, such as a run of the editor's play mode: it makes a UWorld of
 * the scene, and ends it when destroyed. Components only the module knows leave the scene with it, which must still
 * exist. Add it after the physics and audio systems: what touched in a step is told in the same fixed update, and the
 * loop destroys it while the code can still use them.
 *
 * The first session makes the game instance, which stays while the loop changes scenes (FEngineLoop::EndScene): it goes
 * with the session that ends otherwise.
 */
class FGameplaySessionSystem final : public FSystem
{
public:
	/** Only one session of a host at a time (checked). */
	FGameplaySessionSystem(FGameplayHost& InHost, FScene& InScene, const FGameplaySessionDesc& Desc);
	~FGameplaySessionSystem() override;

	FGameplaySessionSystem(const FGameplaySessionSystem&) = delete;
	FGameplaySessionSystem& operator=(const FGameplaySessionSystem&) = delete;

	void OnFixedUpdate(FScene& InScene, double FixedDeltaSeconds) override;
	void OnUpdate(FScene& InScene, double DeltaSeconds) override;
	void OnPausedUpdate(FScene& InScene, double DeltaSeconds) override;

private:
	FGameplayHost& Host;
	FScene& Scene;
	std::unique_ptr<FPrefabSpawner> Prefabs;
	std::unique_ptr<UWorld> World;
};
