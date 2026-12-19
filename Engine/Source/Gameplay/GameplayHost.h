#pragma once

#include "Core/PrefabSpawner.h"
#include "Core/System.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/World.h"

#include <filesystem>
#include <memory>

class FAssetManager;
class FGameModule;
class FInputState;
class FTypeRegistry;
class FWidgetInput;
class IAudioEngine;
class IPhysicsWorld;

/**
 * Holds a game's C++ code for a program that runs it: the loaded game module and the classes there are. It outlives the
 * sessions (FGameplaySessionSystem) in which the code runs.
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

	const FClassRegistry& GetClasses() const { return Classes; }

	/** The world of the session that runs, or null. */
	UWorld* GetWorld() const { return World; }

private:
	friend class FGameplaySessionSystem;

	bool bReloads;
	FClassRegistry Classes;
	std::unique_ptr<FGameModule> Module;
	UWorld* World = nullptr;
};

/** What a session gives the game's code to work with; all of it must outlive the session. */
struct FGameplaySessionDesc
{
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	IPhysicsWorld* Physics = nullptr;
	IAudioEngine* Audio = nullptr;
	const FInputState* Input = nullptr;
	const FWidgetInput* WidgetInput = nullptr;
	/**
	 * The loop it runs in, which UWorld::QuitGame asks to quit, SetGamePaused to pause, and the player's controller to
	 * capture the mouse.
	 */
	FEngineLoop* Loop = nullptr;
	/** The project's game mode class and input mappings (see FWorldDesc). */
	std::string GameMode;
	FProjectInput PlayerInput;
};

/**
 * Runs the game's C++ code for one session of a scene, such as a run of the editor's play mode: it makes a UWorld of
 * the scene, and ends it when destroyed. Components only the module knows leave the scene with it, which must still
 * exist. Add it after the physics and audio systems: what touched in a step is told in the same fixed update, and the
 * loop destroys it while the code can still use them.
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
