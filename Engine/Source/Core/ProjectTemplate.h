#pragma once

#include "Core/CoreTypes.h"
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

/** The language a new project's game code starts in. Projects can use both. */
enum class EProjectLanguage : uint8
{
	Cpp,
	CSharp,
};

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
 * Checks a name for a new project. The game's C++ module is named after it, or the C# namespace and assembly of its
 * scripts, so it must be a PascalCase identifier: an upper case letter A-Z, then letters, digits or underscores, at
 * most 64 characters, and not a name that game code already sees (System, PolygonPounder, Gameplay). Returns an empty
 * string for a good name, or why the name cannot be used.
 */
std::string CheckProjectName(std::string_view Name);

/**
 * Creates a game project from the built-in template in Root, which must be missing or an empty folder:
 *
 *     Project.json                     names everything below
 *     Scenes/Main.scene.json           the start scene: a sun, the ground and a cube that turns, seen from a Player
 *                                      Start (C++) or a camera (C#)
 *     .gitignore                       what is built from the project, and the editor's layout file
 *
 * and for C++ code, which makes the cube a Spinner, names the game mode in Project.json and gives it input mappings to
 * bind to (MoveForward and MoveRight on W, A, S and D and a gamepad's left stick, Turn and LookUp on the mouse,
 * TurnRate and LookUpRate on the right stick, Jump on Space and the bottom face button):
 *
 *     CMakeLists.txt                   builds the game's module, Binaries/<Name>.dll (.so, .dylib), when the editor or
 *                                      whoever runs it passes the engine to build for (PP_ENGINE)
 *     Source/<Name>GameModeBase.h, .cpp
 *                                      A<Name>GameModeBase, the game mode, whose default pawn (ADefaultPawn) flies
 *                                      and looks around with the mouse or a gamepad
 *     Source/Spinner.h, Spinner.cpp    ASpinner, an actor that turns
 *
 * or for C# code, which gives the cube a script:
 *
 *     Scripts/<Name>.Scripts.csproj    the game's C# scripts, built into Scripts/bin/<Name>.Scripts.dll once
 *                                      ScriptEngineAssemblyProperty is passed to the build
 *     Scripts/Spin.cs                  <Name>.Spin, a script that turns its entity
 *
 * When a file cannot be written, the ones written before it stay.
 */
FProjectTemplateResult CreateProjectFromTemplate(const std::filesystem::path& Root,
												 std::string_view Name,
												 EProjectLanguage Language = EProjectLanguage::Cpp);

/**
 * Prepares an existing project for C++ code: writes the CMakeLists.txt of the template (unless there is one), names the
 * module after the project in Project.json, leaving its other settings as they are, and adds the build's folders to its
 * .gitignore, if it has one. Returns an empty string, with the module's name in OutModule, or why it cannot. The
 * project's code goes into GameSourceFolder.
 */
std::string AddGameModuleToProject(const std::filesystem::path& Root, std::string& OutModule);

/** The folder of a project that holds its C++ code. */
inline constexpr const char* GameSourceFolder = "Source";
