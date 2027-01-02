#pragma once

#include "Core/CoreTypes.h"

#include <span>
#include <string_view>

/**
 * What the shaders of materials from the Material Editor are made with: the engine's own shader code that they include
 * (Engine/Shaders). The editor puts it around the code of a graph and compiles that (Editor/MaterialShader.h); the
 * renderer runs what came out. The files are a part of the program, so the editor needs no folder of shaders.
 */
struct FShaderInclude
{
	/** As in #include "...". */
	std::string_view Name;
	std::string_view Text;
};

std::span<const FShaderInclude> GetMaterialIncludes();

/** Null if there is none of that name. */
const FShaderInclude* FindMaterialInclude(std::string_view Name);

/**
 * Stands for all that compiled materials and the renderer have to agree about. A material that was compiled for another
 * one (FCompiledMaterial::InterfaceId) would read its data from the wrong places, and is refused.
 */
uint64 GetMaterialInterfaceId();
