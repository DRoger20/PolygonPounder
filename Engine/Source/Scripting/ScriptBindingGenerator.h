#pragma once

#include "Core/Reflection.h"

#include <string>

/**
 * Generates the C# side of every reflected enum and component type: an enum per FEnumInfo and a sealed class per
 * FComponentTypeInfo whose properties read and write the engine's data through the script host. Classes rather than
 * structs, because C# rejects assignments through a struct returned by value (entity.Transform.Position = ...). The
 * build runs this (PolygonPounderBindGen) over RegisterEngineTypes, so the scripting API always matches the engine.
 *
 * C# names follow the reflected ones. A component whose name the hand-written API already uses (Script, Entity,
 * Scene, ...) gets a "Component" suffix, and a property whose name its class already uses (Entity, ToString, the
 * struct's own name, ...) gets a "Value" suffix. Returns false with OutError set if a name is not a C# identifier or
 * two generated types would collide.
 */
bool GenerateScriptBindings(const FTypeRegistry& Types, std::string& OutSource, std::string& OutError);

/** The C# class name GenerateScriptBindings uses for a component type. */
std::string GetScriptComponentName(const FComponentTypeInfo& Type);
