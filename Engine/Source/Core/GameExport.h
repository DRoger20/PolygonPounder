#pragma once

#include "Core/CoreTypes.h"

#include <filesystem>
#include <string>
#include <vector>

struct FGameExportDesc
{
	/** The project to export: the folder holding its Project.json. */
	std::filesystem::path ProjectRoot;
	/**
	 * Where the game goes: a new or empty folder, or one an earlier export wrote, whose files are then replaced (other
	 * files in it are kept). It may lie inside the project, and is then left out of the content, but may not be the
	 * project folder or contain it.
	 */
	std::filesystem::path OutputFolder;
	/**
	 * The Player app (Engine/Tools/Player). Everything in its folder (the libraries it loads, the Managed folder with
	 * the engine's assembly) is copied with it, but for its debugging symbols, and the executable is named after the
	 * project, keeping its extension.
	 */
	std::filesystem::path PlayerExecutable;
	/**
	 * The project's compiled C++ code (GetGameModulePath), relative to the project; needed if its Project.json names a
	 * GameModule. It must have been compiled for the player's build of the engine, which the player checks.
	 */
	std::filesystem::path GameModule;
};

struct FGameExportResult
{
	bool bSuccess = false;
	/** Why the export failed. Checks come first, so nothing is written unless copying itself fails. */
	std::string Error;
	/** Problems that did not stop the export, such as unknown settings in Project.json. */
	std::vector<std::string> Warnings;
	/** The game's executable in the output folder. */
	std::filesystem::path Executable;
	/** Every file the export wrote, relative to the output folder with forward slashes, sorted (the manifest aside). */
	std::vector<std::string> Files;
};

/** The file an export writes into its folder listing the files it wrote, so the next export there can replace them. */
inline constexpr const char* GameExportManifestName = "PolygonPounderExport.json";

/**
 * Exports a project as a game that runs without the editor. The output folder gets the Player, renamed after the
 * project, with its folder's libraries and Managed folder; Project.json without the C# project (its sources stay
 * behind); the project's content; its compiled C++ code; and its built script assemblies, with their .pdb files.
 *
 * The content is every file of the project folder except hidden files and folders (names starting with '.'), the
 * editor's window layout (Editor.ini), the Saved folder with what the game saved in the editor, the C# project's
 * sources (.cs, .csproj and .sln files under its folder) and build folders (bin and obj next to the .csproj), the
 * output folder or any other earlier export, and, in a project with C++ code, its CMakeLists.txt and the folders
 * Source, Intermediate and Binaries. It fails, writing nothing, if the project has no usable name (CheckProjectName),
 * names no start scene or one that does not exist, has C++ code or a script assembly that is not built, or has a file
 * where the player has one of the same name.
 */
FGameExportResult ExportGame(const FGameExportDesc& Desc);
