#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <filesystem>
#include <string>
#include <vector>

/** How the game's window opens (Project.json's "Window"). The editor does not use it. */
struct FProjectWindow
{
	static constexpr int32 MaxSize = 16384;

	/** The window's title; empty for the project's Name. */
	std::string Title;
	/** The window's size in screen coordinates, from 1 to MaxSize; also the size of offscreen screenshots. */
	int32 Width = 1280;
	int32 Height = 720;
	/** Fills the primary monitor at its current resolution instead of opening a window of the size above. */
	bool bFullscreen = false;
	/** Whether the player can resize the window. */
	bool bResizable = true;

	bool operator==(const FProjectWindow&) const = default;
};

/**
 * A game project's settings, kept in Project.json at the project's root folder:
 *
 *     { "Format": "PolygonPounderProject", "Version": 1, "Name": "Pong",
 *       "StartScene": "Scenes/Main.scene.json",
 *       "GameModule": "Pong",
 *       "ScriptProject": "Scripts/Pong.Scripts.csproj",
 *       "ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll"],
 *       "Window": { "Title": "Pong!", "Width": 1280, "Height": 720, "Fullscreen": false, "Resizable": true } }
 *
 * Paths are relative to the project folder, with forward slashes, and may not lead out of it (see
 * FAssetManager::NormalizeReference); they are stored normalised. Every setting is optional, and so is each of the
 * window's.
 */
struct FProject
{
	static constexpr const char* FileName = "Project.json";
	static constexpr const char* FormatName = "PolygonPounderProject";
	static constexpr int32 FormatVersion = 1;

	std::string Name;
	/** The scene a game and the editor open first, or empty for none. */
	std::string StartScene;
	/**
	 * The name of the game's C++ code (FGameModule), or empty without any: the library its CMakeLists.txt builds into
	 * Binaries (GetGameModulePath). An identifier.
	 */
	std::string GameModule;
	/** The C# project that builds the script assemblies (the editor's Compile builds it with dotnet), or empty.
	 */
	std::string ScriptProject;
	/** The game's C# script assemblies, loaded in this order. */
	std::vector<std::string> ScriptAssemblies;
	FProjectWindow Window;

	bool operator==(const FProject&) const = default;
};

struct FProjectLoadResult
{
	/** False only when the document is not a project file at all; Error then says why. */
	bool bSuccess = false;
	std::string Error;
	/** Settings that were skipped (unknown names, values of the wrong type, paths outside the project). */
	std::vector<std::string> Warnings;
	FProject Project;
};

/**
 * Reads a project document. Like scene files, project files are written by hand and by AI agents, so only a wrong
 * format or version fails; anything else that is wrong becomes a warning naming the setting, and the setting keeps
 * its default.
 */
FProjectLoadResult LoadProject(const FJson& Document);

/** LoadJsonFile followed by LoadProject. Unreadable or unparsable files fail with the reason in Error. */
FProjectLoadResult LoadProjectFile(const std::filesystem::path& File);

/** The project as a document LoadProject reads back unchanged. */
FJson SaveProject(const FProject& Project);
