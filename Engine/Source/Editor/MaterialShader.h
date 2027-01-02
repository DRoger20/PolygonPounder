#pragma once

#include "Core/Material.h"
#include "Editor/MaterialGraph.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Why a graph cannot be compiled, or something in it that is likely a mistake. */
struct FMaterialProblem
{
	/** The node that it is about; 0 is the Material node. */
	uint32 Node = 0;
	/** For people, with the node's name. */
	std::string Message;

	bool operator==(const FMaterialProblem&) const = default;
};

/** A graph as shader code. */
struct FMaterialSource
{
	/** All but the Shaders. */
	FCompiledMaterial Material;
	/** GLSL without includes, in the order of EMaterialShader. Empty for those that the material does not need. */
	std::array<std::string, NumMaterialShaders> Shaders;
};

/** Whether a graph's settings leave an input of the Material node any effect: an unlit surface has no roughness. */
bool IsMaterialInputUsed(const FMaterialGraph& Graph, std::string_view Input);

/**
 * Writes the shader code for a graph, for the nodes that lead to the Material node. Nothing, with the reasons, if nodes
 * do not fit together. The code does not depend on what numbers and textures the graph has, unless a property says so
 * (FMaterialPropertyType::bCompiledIn), and two graphs with the same FCompiledMaterial::SourceId have the same code.
 */
std::optional<FMaterialSource> MakeMaterialSource(const FMaterialGraph& Graph,
												  std::vector<FMaterialProblem>& OutProblems);
