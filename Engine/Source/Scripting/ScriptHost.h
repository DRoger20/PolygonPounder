#pragma once

#include "Core/AssetManager.h"
#include "Core/AudioTypes.h"
#include "Core/Components.h"
#include "Core/Entity.h"
#include "Core/LandscapeLibrary.h"
#include "Core/NavigationTypes.h"
#include "Core/PhysicsTypes.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class FInputState;
class FLevelLoader;
class FSaveGameStore;
class FWidgetInput;

struct FScriptHostDesc
{
	/** Folder holding PolygonPounder.Scripting.dll and its .runtimeconfig.json (the engine's managed build output). */
	std::filesystem::path EngineAssemblyDirectory;
	/** The folder of the .NET to run, laid out as an installed one is; empty for the one installed on the machine. */
	std::filesystem::path DotNetRoot;
	/** Reflected component types scripts can use. Must outlive the host. */
	const FTypeRegistry* Types = nullptr;
	/** Resolves Assets.Load and the prefabs of Scene.Instantiate. Optional; must outlive the host. */
	FAssetManager* Assets = nullptr;
	/** Keyboard and mouse state read by the Input class. Optional (input then reads as released). */
	const FInputState* Input = nullptr;
	/** The physics world the Physics class uses and whose collision events scripts receive. Optional. */
	IPhysicsWorld* Physics = nullptr;
	/** Finds the ways of the Navigation class. Optional. */
	INavigationSystem* Navigation = nullptr;
	/** The audio engine the Audio class plays through. Optional. */
	IAudioEngine* Audio = nullptr;
};

/** The folder of the .NET installed on this machine, or an empty path without one. Starts nothing. */
std::filesystem::path FindDotNetRoot();

/**
 * Runs C# scripts. It starts the .NET runtime (through hostfxr), loads the engine's managed assembly and game script
 * assemblies, and drives one instance per entry of each entity's FScriptComponent through its lifecycle: OnStart
 * before the first update, OnFixedUpdate per fixed step, OnUpdate per frame, and OnDestroy at the start of the update
 * after the entity, its Script component or the instance's entry disappears. An entity's scripts receive each event
 * in the order of their entries. When the entries change, each entry keeps the first instance of its class that no
 * earlier entry claimed, so the other scripts keep running and keep their state.
 *
 * The .NET runtime starts once per process and is never unloaded; script assemblies are unloaded with the host.
 * Only one host may exist at a time. All calls must come from one thread (the game thread). Script exceptions are
 * caught and logged; they never propagate into the engine.
 *
 * Script fields: the public fields and settable properties of a script class whose type is bool, int, uint, float,
 * Vector2/3/4, Quaternion, string, Entity or Asset. Each new instance receives the values stored in its component's
 * FScriptComponent::Fields before OnStart.
 *
 * Collisions: in FixedUpdate, after starting new scripts and before OnFixedUpdate, the host passes each collision
 * event of the physics world's latest step to the scripts of both entities (OnCollisionEnter/Exit, or
 * OnTriggerEnter/Exit when either is a trigger), once per step. Run the script system right after the physics
 * system in every fixed update so scripts hear about each step's collisions in the same fixed update.
 *
 * Buttons of the user interface: in Update, after starting new scripts and before OnUpdate, the host passes what the
 * mouse did to a button in this frame (SetWidgetInput) to the scripts of its entity and then of those above it
 * (OnButtonClicked and its sisters).
 */
class FScriptHost
{
public:
	/** Returns nullptr (after logging why) if .NET or the engine assembly cannot be started. */
	static std::unique_ptr<FScriptHost> Create(const FScriptHostDesc& Desc);

	/** Frees every script instance without calling OnDestroy (see DestroyAllScripts) and unloads the scripts. */
	~FScriptHost();

	FScriptHost(const FScriptHost&) = delete;
	FScriptHost& operator=(const FScriptHost&) = delete;

	/**
	 * Loads a game assembly and registers its script classes. Returns false (after logging why) on failure. The file
	 * is read into memory, so it can be rebuilt while the game runs and then picked up by ReloadAssemblies.
	 */
	bool LoadAssembly(const std::filesystem::path& Path);

	/**
	 * True once LoadAssembly has loaded the assembly at Path, which ReloadAssemblies then reloads. An assembly that
	 * did not exist yet (a new project's scripts before their first build) needs LoadAssembly, not a reload.
	 */
	bool IsAssemblyLoaded(const std::filesystem::path& Path) const;

	/**
	 * Hot reload: loads every assembly LoadAssembly loaded again, from the same paths, and replaces every script
	 * instance with one of the new classes. First it brings the scripts up to date with the scene, as an update would.
	 * Each new instance receives the old one's script field values (and, for fields the old class did not have, the
	 * values saved on its entry), then OnReloaded instead of OnStart; old instances get no OnDestroy. Private fields
	 * start from their initial values. Classes that no longer exist are reported, and retried after LoadAssembly.
	 * Returns false (after logging why) if an assembly could not be loaded again.
	 */
	bool ReloadAssemblies(FScene& Scene);

	/**
	 * Diagnostic for hot reload: forces garbage collections and returns how many script assembly contexts that earlier
	 * reloads unloaded are still alive. More than 0 means something still references an old script type (for example
	 * a delegate registered somewhere that outlives the scripts), so the old assemblies stay in memory.
	 */
	uint32 GetNumUnloadingScriptContexts();

	/** Creates and starts instances for new scripts, then runs OnFixedUpdate on every started script. */
	void FixedUpdate(FScene& Scene, double FixedDeltaSeconds);

	/** Creates and starts instances for new scripts, runs OnUpdate on every started script, advances script time. */
	void Update(FScene& Scene, double DeltaSeconds);

	/** The same while the game is paused, with OnPausedUpdate: game time (Time.TotalTime) stands still. */
	void UpdatePaused(FScene& Scene, double DeltaSeconds);

	/** Runs OnDestroy for every script instance and frees them, e.g. before unloading a scene. */
	void DestroyAllScripts(FScene& Scene);

	/** Swaps the input that scripts read; nullptr makes every key and button read as released. */
	void SetInput(const FInputState* Input);

	/**
	 * Swaps the physics world scripts use; nullptr makes the Physics class throw. Collision events of steps the
	 * new world ran before are not delivered.
	 */
	void SetPhysics(IPhysicsWorld* Physics);

	/** Swaps what finds ways for scripts; nullptr makes the Navigation class throw. */
	void SetNavigation(INavigationSystem* Navigation);
	/** Swaps where scripts find the ground of landscapes; with nullptr there is none. */
	void SetLandscapes(const FLandscapeLibrary* Landscapes);

	/** Swaps where scripts hear of the user interface's buttons from; nullptr for nowhere. */
	void SetWidgetInput(const FWidgetInput* WidgetInput);

	/** Swaps the audio engine scripts use; nullptr makes the Audio class throw. */
	void SetAudio(IAudioEngine* Audio);

	/** Swaps where SaveGame keeps games; nullptr for nowhere: saving then fails with an error in the log. */
	void SetSaveGames(const FSaveGameStore* SaveGames);

	/**
	 * The loop the scripts run in, which Application.Quit asks to quit, Application.IsPaused pauses, Scene.Load asks
	 * to play another scene, and Input.IsMouseCaptured asks for the mouse. With none (the default), they only log a
	 * warning. Must outlive the host, or be taken away again.
	 */
	void SetLoop(FEngineLoop* Loop);

	/**
	 * What reads scenes in the background for Scene.Preload and Scene.LoadingProgress. With none (the default), nothing
	 * is read and a warning says so. Must outlive the host, or be taken away again.
	 */
	void SetLevels(FLevelLoader* Levels);

	/** Script instances currently alive, as counted by the managed side. */
	uint32 GetNumScripts() const;

	/** True if the entity has at least one live script instance. */
	bool HasScript(FEntity Entity) const;

	/** Live script instances on the entity (entries whose class could not be created have none). */
	uint32 GetNumScripts(FEntity Entity) const;

	/**
	 * What the entity's running scripts hold now: one entry per live instance, in the order of its Script component's
	 * entries, with the class name and the current values of its script fields (as DescribeScript lists them). For
	 * tools that watch a game play, such as an agent checking a score. Empty for an entity without live scripts.
	 * Reading a property runs its getter, so the scene is the one the scripts run in.
	 */
	std::vector<FScriptEntry> GetLiveScripts(FScene& Scene, FEntity Entity);

	/**
	 * The script fields of a class with the values a new instance starts with, fields before properties, each in
	 * declaration order (base classes first). This is what an editor lists for a Script component. Creates a
	 * throwaway instance, so the class's constructor runs. Returns nothing (after logging why) if the class is
	 * unknown or cannot be created.
	 */
	std::optional<std::vector<FScriptField>> DescribeScript(std::string_view ClassName);

	/**
	 * The full names of the script classes the loaded assemblies define (non-abstract classes deriving from Script), in
	 * ordinal order: what an editor offers for a Script component's entries.
	 */
	std::vector<std::string> GetScriptClasses() const;

	/** Converts between entities and the 64-bit handles C# uses (generation high, index plus one low; 0 is null). */
	static uint64 ToHandle(FEntity Entity);
	static FEntity FromHandle(uint64 Handle);

private:
	FScriptHost();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};

/** Runs a script host from the engine loop: OnFixedUpdate in fixed steps and OnUpdate, or OnPausedUpdate, per frame. */
class FScriptSystem : public FSystem
{
public:
	explicit FScriptSystem(FScriptHost& InHost) : Host(InHost) {}

	void OnFixedUpdate(FScene& Scene, double FixedDeltaSeconds) override { Host.FixedUpdate(Scene, FixedDeltaSeconds); }
	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Host.Update(Scene, DeltaSeconds); }
	void OnPausedUpdate(FScene& Scene, double DeltaSeconds) override { Host.UpdatePaused(Scene, DeltaSeconds); }

private:
	FScriptHost& Host;
};

/** What a session gives its scripts to work with: each may be null, and must outlive the session. */
struct FScriptSessionDesc
{
	IPhysicsWorld* Physics = nullptr;
	INavigationSystem* Navigation = nullptr;
	const FLandscapeLibrary* Landscapes = nullptr;
	IAudioEngine* Audio = nullptr;
	const FInputState* Input = nullptr;
	const FWidgetInput* WidgetInput = nullptr;
	/** Where scripts save the player's progress (FScriptHost::SetSaveGames). */
	const FSaveGameStore* SaveGames = nullptr;
	/** The loop the session runs in (FScriptHost::SetLoop). */
	FEngineLoop* Loop = nullptr;
	/** Reads scenes in the background (FScriptHost::SetLevels). */
	FLevelLoader* Levels = nullptr;
};

/**
 * Runs the scripts of one session of a scene, such as a run of the editor's play mode, with a host that outlives the
 * session. It connects the host to what the session has. When destroyed it runs every script's OnDestroy, then
 * disconnects them, so the host is ready for the next session. Add it after the systems of what it connects: the loop
 * destroys it first, while scripts can still use them.
 */
class FScriptSessionSystem final : public FScriptSystem
{
public:
	FScriptSessionSystem(FScriptHost& InHost, FScene& InScene, const FScriptSessionDesc& Desc);
	~FScriptSessionSystem() override;

	FScriptSessionSystem(const FScriptSessionSystem&) = delete;
	FScriptSessionSystem& operator=(const FScriptSessionSystem&) = delete;

private:
	FScriptHost& SessionHost;
	FScene& Scene;
};
