#pragma once

#include "Core/AssetManager.h"
#include "Core/Entity.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <filesystem>
#include <memory>

class FInputState;

struct FScriptHostDesc
{
	/** Folder holding PolygonPounder.Scripting.dll and its .runtimeconfig.json (the engine's managed build output). */
	std::filesystem::path EngineAssemblyDirectory;
	/** Reflected component types scripts can use. Must outlive the host. */
	const FTypeRegistry* Types = nullptr;
	/** Resolves Assets.Load and the prefabs of Scene.Instantiate. Optional; must outlive the host. */
	FAssetManager* Assets = nullptr;
	/** Keyboard and mouse state read by the Input class. Optional (input then reads as released). */
	const FInputState* Input = nullptr;
};

/**
 * Runs C# scripts. It starts the .NET runtime (through hostfxr), loads the engine's managed assembly and game script
 * assemblies, and drives one script instance per entity with an FScriptComponent through its lifecycle:
 * OnStart before the first update, OnFixedUpdate per fixed step, OnUpdate per frame, and OnDestroy at the start of
 * the update after the entity or its Script component disappears (or the class name changes).
 *
 * The .NET runtime starts once per process and is never unloaded; script assemblies are unloaded with the host.
 * Only one host may exist at a time. All calls must come from one thread (the game thread). Script exceptions are
 * caught and logged; they never propagate into the engine.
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

	/** Loads a game assembly and registers its script classes. Returns false (after logging why) on failure. */
	bool LoadAssembly(const std::filesystem::path& Path);

	/** Creates and starts instances for new scripts, then runs OnFixedUpdate on every started script. */
	void FixedUpdate(FScene& Scene, double FixedDeltaSeconds);

	/** Creates and starts instances for new scripts, runs OnUpdate on every started script, advances script time. */
	void Update(FScene& Scene, double DeltaSeconds);

	/** Runs OnDestroy for every script instance and frees them, e.g. before unloading a scene. */
	void DestroyAllScripts(FScene& Scene);

	/** Swaps the input that scripts read; nullptr makes every key and button read as released. */
	void SetInput(const FInputState* Input);

	/** Script instances currently alive, as counted by the managed side. */
	uint32 GetNumScripts() const;

	/** True if the entity has a live script instance. */
	bool HasScript(FEntity Entity) const;

	/** Converts between entities and the 64-bit handles C# uses (generation high, index plus one low; 0 is null). */
	static uint64 ToHandle(FEntity Entity);
	static FEntity FromHandle(uint64 Handle);

private:
	FScriptHost();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};

/** Runs a script host from the engine loop: OnFixedUpdate in fixed steps and OnUpdate once per frame. */
class FScriptSystem : public FSystem
{
public:
	explicit FScriptSystem(FScriptHost& InHost) : Host(InHost) {}

	void OnFixedUpdate(FScene& Scene, double FixedDeltaSeconds) override { Host.FixedUpdate(Scene, FixedDeltaSeconds); }
	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Host.Update(Scene, DeltaSeconds); }

private:
	FScriptHost& Host;
};
