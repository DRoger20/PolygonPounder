#pragma once

#include "Core/Project.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/**
 * The MSBuild property through which a game's script project finds the engine's scripting assembly
 * (PolygonPounder.Scripting.dll). Whoever builds the scripts passes it (-p:PPEngineAssembly=<path>), so project files
 * hold no machine specific paths: the editor passes the assembly in the Managed folder next to it.
 */
inline constexpr const char* ScriptEngineAssemblyProperty = "PPEngineAssembly";

struct FProjectTemplateResult
{
	/** False when the project could not be created; Error then says why. */
	bool bSuccess = false;
	std::string Error;
	/** The settings written to Project.json. */
	FProject Project;
	/** The files written, relative to the project folder, with forward slashes. */
	std::vector<std::string> Files;
};

/**
 * Checks a name for a new project. It becomes the C# namespace and assembly name of the game's scripts, so it must
 * be a PascalCase identifier: an upper case letter A-Z, then letters, digits or underscores, at most 64 characters,
 * and not a namespace scripts already use (System, PolygonPounder). Returns an empty string for a good name, or why
 * the name cannot be used.
 */
std::string CheckProjectName(std::string_view Name);

/**
 * Creates a game project from the built-in template in Root, which must be missing or an empty folder:
 *
 *     Project.json                     names everything below
 *     Scenes/Main.scene.json           the start scene: a camera, a sun, a ground plane and a cube running Spin
 *     Scripts/<Name>.Scripts.csproj    the game's C# scripts, built into Scripts/bin/<Name>.Scripts.dll
 *     Scripts/Spin.cs                  <Name>.Spin, a script that turns its entity
 *     .gitignore                       the scripts' build output and the editor's layout file
 *
 * The scripts compile once ScriptEngineAssemblyProperty is passed to the build. When a file cannot be written, the
 * ones written before it stay.
 */
FProjectTemplateResult CreateProjectFromTemplate(const std::filesystem::path& Root, std::string_view Name);
