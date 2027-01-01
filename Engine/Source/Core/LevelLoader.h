#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

class FAssetManager;
class FEngineLoop;
class FTypeRegistry;

/** A scene to play in place of the one that plays. */
struct FLevelChange
{
	/** What the game asked for: a path inside the project, or the empty path of a scene that was never saved. */
	std::string Path;
	/** Its document, if that was read already. */
	std::optional<FJson> Document;
};

/**
 * Reads scenes of a project, with all the assets that they need, on other threads while a game plays, so that neither
 * opening one nor adding it to the one that plays (FLevelStreamingSystem) makes the game wait. What needs the systems
 * of the main thread, such as giving a texture to the GPU, is done a little in each frame.
 *
 * What a scene needs is what loading it would load: it is loaded once to find out, into a scene that nobody sees.
 * Assets that only the game's code names are not among them.
 *
 * It also decides what plays when the game asks for another scene (FEngineLoop::RequestScene). In a project with a
 * loading scene, that one plays until the other is ready; without one, the game waits while several threads read it.
 *
 * For whoever drives the loop, and one thread. It outlives the sessions, and the assets' systems outlive it.
 */
class FLevelLoader
{
public:
	FLevelLoader(const FTypeRegistry& Types, FAssetManager& Assets);
	/** Waits for the files that are being read. */
	~FLevelLoader();

	FLevelLoader(const FLevelLoader&) = delete;
	FLevelLoader& operator=(const FLevelLoader&) = delete;

	/** What plays while the scene that the game asked for is read; empty for nothing. */
	void SetLoadingScene(std::string Path);
	const std::string& GetLoadingScene() const;

	/**
	 * Begins to read a scene or prefab of the project, unless it has begun already. False, after logging why under
	 * LogCategory (a literal), if there is no such file.
	 */
	bool Preload(std::string_view Reference, const char* LogCategory);

	/** How much of a scene that was preloaded is there, from 0 to 1. 1 too if it turned out to be unusable. */
	float GetProgress(std::string_view Reference) const;

	/** True when nothing of a scene that was preloaded is missing any more, or it turned out to be unusable. */
	bool IsPreloaded(std::string_view Reference) const;

	/**
	 * The document of a scene that was preloaded, which is forgotten with this: its assets stay. Nothing if it is not
	 * ready or unusable, or its file has changed since.
	 */
	std::optional<FJson> TakeDocument(std::string_view Reference);

	/** How much of the scene that the game asked for is there, for loading scenes: from 0 to 1, and 1 without any. */
	float GetOpeningProgress() const;

	/** Takes what other threads have read, for about so many seconds: one asset at least, if there is any. */
	void Update(double BudgetSeconds);

	/** Waits until all is there that was asked for. */
	void Finish();
	/** Waits until one scene that was preloaded is there. */
	void Finish(std::string_view Reference);

	/**
	 * For each frame, before the loop's Tick: takes what other threads have read, and the scene that the game asked
	 * for, and returns what is to play from now on, if that is something else. A scene that is being read and turns out
	 * to be unusable is returned too, so that loading it says what is wrong with it.
	 */
	std::optional<FLevelChange> Update(FEngineLoop& Loop);

private:
	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};
