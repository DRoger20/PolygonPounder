#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <filesystem>
#include <string>
#include <vector>

/**
 * A game project's settings, kept in Project.json at the project's root folder:
 *
 *     { "Format": "PolygonPounderProject", "Version": 1, "Name": "Pong",
 *       "StartScene": "Scenes/Main.scene.json",
 *       "ScriptProject": "Scripts/Pong.Scripts.csproj",
 *       "ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll"] }
 *
 * Paths are relative to the project folder, with forward slashes, and may not lead out of it (see
 * FAssetManager::NormalizeReference); they are stored normalised. Every setting is optional.
 */
struct FProject
{
	static constexpr const char* FileName = "Project.json";
	static constexpr const char* FormatName = "PolygonPounderProject";
	static constexpr int32 FormatVersion = 1;

	std::string Name;
	/** The scene a game and the editor open first, or empty for none. */
	std::string StartScene;
	/** The C# project that builds the script assemblies (the editor's Build Scripts builds it with dotnet), or empty.
	 */
	std::string ScriptProject;
	/** The game's C# script assemblies, loaded in this order. */
	std::vector<std::string> ScriptAssemblies;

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
