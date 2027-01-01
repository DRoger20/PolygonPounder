#pragma once

#include "Core/Project.h"
#include "Core/Scene.h"

#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <memory>
#include <string>

class FInputState;
class FRenderDevice;
class FRenderer;

struct FGameDesc
{
	/** The game's project folder; its Project.json names the start scene, the C++ code and the script assemblies. */
	std::filesystem::path ProjectRoot;
	/** The folder of the engine's managed assembly (PolygonPounder.Scripting.dll); the player's is Managed next to it.
	 */
	std::filesystem::path EngineAssemblyDirectory;
	/** The .NET that the game brings for its C# scripts; empty for the one installed on the machine. */
	std::filesystem::path DotNetRoot;
	/** The keyboard and mouse the game reads (the window's, for a player); it must outlive the game. Null: no input. */
	const FInputState* Input = nullptr;
	/**
	 * Where the game keeps the player's progress (FSaveGameStore). Empty for the place the system has for it:
	 * <GetUserDataFolder()>/<the project's name>/Saved/SaveGames.
	 */
	std::filesystem::path SaveFolder;
	/** Plays sound on the audio device; otherwise sounds are mixed silently. */
	bool bAudible = false;
};

/**
 * A project's game as an exported game runs it: the project's start scene playing with every module the build has
 * (physics, audio, C++ code, C# scripts), the same session systems as the editor's play mode (AddGameSessionSystems),
 * and a renderer to draw it through the scene's camera. The caller owns the window or offscreen target and the frame
 * timing; the Player app is the program around it.
 *
 * The .NET runtime starts only when the project lists script assemblies, and only one script host may exist at a time
 * in a process (see FScriptHost). Teardown runs the EndPlay and OnDestroy of the game's code first, then frees the
 * modules.
 */
class FGame
{
public:
	/**
	 * Loads the project and its start scene and starts the modules. Returns nullptr, after logging why, if Project.json
	 * cannot be read, names no start scene, the start scene cannot be loaded or the renderer cannot be created. With a
	 * loading scene, that one plays first, and the game quits if the start scene turns out to be unusable. Scene
	 * warnings, and C++ code or script assemblies that fail to load are logged, and the game runs without what they
	 * affect.
	 */
	static std::unique_ptr<FGame> Create(FRenderDevice& Device, const FGameDesc& Desc);
	~FGame();

	FGame(const FGame&) = delete;
	FGame& operator=(const FGame&) = delete;

	/**
	 * Runs one frame: fixed steps of physics and scripts' OnFixedUpdate as time has passed, then the updates. If the
	 * game asked for another scene in the last one (UWorld::OpenLevel, or Scene.Load in a script), that scene is loaded
	 * first and takes the place of the one that played, unless it cannot be loaded. In a project with a loading scene,
	 * that one plays meanwhile (FLevelLoader).
	 */
	void Update(double DeltaSeconds);

	/** Draws the scene through its camera into Target (the swapchain's backbuffer, or an offscreen target). */
	bool Render(nvrhi::ITexture* Target);

	const FRenderer& GetRenderer() const;

	const FProject& GetProject() const;

	FScene& GetScene();
	/** The scene that plays, as a path inside the project. */
	const std::string& GetScenePath() const;

	/** True if the game's C++ code runs: Project.json names a GameModule, and it loaded. */
	bool HasGameModule() const;

	/** True if the game's C# scripts run: the build has scripting, and the project's assemblies loaded. */
	bool HasScripting() const;

	/** True once the game asked to end (UWorld::QuitGame, or Application.Quit in a script); whoever runs it closes it.
	 */
	bool IsQuitRequested() const;
	/**
	 * True while the game wants the mouse captured (its player controller does not show the cursor): whoever runs it
	 * hides the cursor and holds it in the window (FWindow::SetCursorCaptured).
	 */
	bool WantsMouseCapture() const;

private:
	FGame();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};
