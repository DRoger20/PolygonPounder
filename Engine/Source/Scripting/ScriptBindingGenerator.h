#pragma once

#include "Core/Reflection.h"

#include <filesystem>
#include <string>

struct FScriptBindingOptions
{
	/** C# namespace of the generated code: "PolygonPounder" for the engine's bindings, the game's own otherwise. */
	std::string Namespace = "PolygonPounder";
	/**
	 * Types another bindings file already covers (a game passes the engine's types): their enums and components are
	 * left out, and their C# names count as taken. Null to generate every type.
	 */
	const FTypeRegistry* Exclude = nullptr;
};

/**
 * Generates the C# side of reflected enum and component types: an enum per FEnumInfo and a sealed class per
 * FComponentTypeInfo whose properties read and write the engine's data through the script host. Classes rather than
 * structs, because C# rejects assignments through a struct returned by value (entity.Transform.Position = ...). The
 * build runs this (PolygonPounderBindGen) over RegisterEngineTypes, so the scripting API always matches the engine;
 * games run it over their own types (see RunScriptBindingTool).
 *
 * C# names follow the reflected ones. A component whose name the hand-written API already uses (Script, Entity,
 * Scene, ...) gets a "Component" suffix, and a property whose name its class already uses (Entity, ToString, the
 * struct's own name, ...) gets a "Value" suffix. Returns false with OutError set if a name is not a C# identifier or
 * two generated types would collide (also with an excluded type).
 */
bool GenerateScriptBindings(const FTypeRegistry& Types,
							const FScriptBindingOptions& Options,
							std::string& OutSource,
							std::string& OutError);

/** The engine's bindings: every type, in the PolygonPounder namespace. */
bool GenerateScriptBindings(const FTypeRegistry& Types, std::string& OutSource, std::string& OutError);

/** The C# class name GenerateScriptBindings uses for a component type. */
std::string GetScriptComponentName(const FComponentTypeInfo& Type);

/**
 * Writes Source to Path unless the file already holds exactly that, so an unchanged file does not trigger a rebuild of
 * the C# project that compiles it. Creates missing folders. Returns false with OutError set if it cannot write.
 */
bool WriteScriptBindingsFile(const std::filesystem::path& Path, const std::string& Source, std::string& OutError);

/**
 * The main function of a binding generator tool: "<tool> <output.cs> [--namespace <Name>]". Without --namespace it
 * writes bindings for every type in Types (the engine's PolygonPounderBindGen). With one it writes only the types
 * RegisterEngineTypes does not register, in that namespace: a game's generator registers the engine's types and its
 * own, then calls this; CMake's PP_AddScriptBindings runs it. Returns the process exit code: 0 on success, 1 if
 * generating or writing failed and 2 for bad arguments (reported on stderr).
 */
int RunScriptBindingTool(const FTypeRegistry& Types, int ArgumentCount, char** Arguments);
