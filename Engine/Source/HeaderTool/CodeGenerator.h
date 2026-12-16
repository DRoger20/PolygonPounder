#pragma once

#include "HeaderTool/HeaderParser.h"

#include <filesystem>
#include <string>
#include <vector>

/** A header of a module, as it was read. */
struct FModuleHeader
{
	/** How the module's code includes it: "Doors/Door.h", or "Gameplay/Actor.h" in the engine. */
	std::string IncludePath;
	/** Where it is, for messages about it. */
	std::string File;
	FParsedHeader Parsed;
};

/** What a "<Header>.generated.h" contains: what GENERATED_BODY stands for in each class of the header. */
std::string GenerateHeaderCode(const FModuleHeader& Header);

/**
 * What a module's "<Module>.gen.cpp" contains: the UClass of each class, and the function Get<Module>Classes, which
 * lists them. For a game module also the functions by which a program loads it (Gameplay/GameModuleApi.h).
 */
std::string
GenerateModuleCode(const std::string& ModuleName, const std::vector<FModuleHeader>& Headers, bool bGameModule);

struct FHeaderToolOptions
{
	/** The module's name: letters, digits and underscores. */
	std::string ModuleName;
	/** Searched for headers, with its subfolders. */
	std::filesystem::path SourceDir;
	/** Gets the generated files, all of them directly; generated headers of earlier runs that are not needed go. */
	std::filesystem::path OutputDir;
	/** What the module's code puts before paths in SourceDir to include a header: "Gameplay/" for the engine's. */
	std::string IncludePrefix;
	bool bGameModule = false;
};

/**
 * Writes the code behind a module's UCLASSes. Every header gets its "<Header>.generated.h", with or without classes, so
 * that a build system knows the files without reading the headers. Files that would stay the same are not written, so
 * that what includes them is not compiled again.
 *
 * Returns the problems, each as a compiler reports them: "File(Line): error: message". If there are any, no file was
 * changed.
 */
std::vector<std::string> RunHeaderTool(const FHeaderToolOptions& Options);
