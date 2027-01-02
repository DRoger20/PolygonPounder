#pragma once

#include "Platform/Process.h"

#include <filesystem>
#include <string>
#include <vector>

/**
 * How to compile a game's C++ code for the build of the engine a program belongs to: with which CMake, build tool and
 * compiler. The engine's build writes it next to its programs (GameBuild.json, see cmake/PPGameBuild.cmake), because
 * only code of the same compiler and settings fits the engine's.
 */
struct FGameBuildSettings
{
	static constexpr const char* FileName = "GameBuild.json";

	/** The CMake program. Empty if games cannot be compiled, which is the default. */
	std::string CMake;
	/** The program that compiles shaders, glslangValidator (FMaterialCompiler). Empty if materials cannot be compiled.
	 */
	std::string ShaderCompiler;
	/** Names the engine's build among others. A game keeps the files of each apart, in Intermediate/<Name>. */
	std::string Name;
	/** The PolygonPounder.cmake that a game's CMakeLists.txt includes (PP_ENGINE). */
	std::filesystem::path EngineFile;
	/** Passed to CMake when it prepares the build, and when it builds. */
	std::vector<std::string> ConfigureArguments;
	std::vector<std::string> BuildArguments;
	/** Passed too when it builds without bKeepBuildServers. */
	std::vector<std::string> NoServersArguments;
	/**
	 * Lets the build tool leave processes running that make the next build faster. Tests turn it off, so that no
	 * process outlives them.
	 */
	bool bKeepBuildServers = true;

	bool CanBuild() const { return !CMake.empty(); }
};

/** Reads the settings from GameBuild.json; false, with the reason, if it is missing or not one. */
bool LoadGameBuildSettings(const std::filesystem::path& File, FGameBuildSettings& OutSettings, std::string& OutError);

/** The commands that compile the C++ code of the project in a folder, to run one after the other. */
std::vector<FProcessDesc> MakeGameBuildCommands(const FGameBuildSettings& Settings,
												const std::filesystem::path& ProjectRoot);
