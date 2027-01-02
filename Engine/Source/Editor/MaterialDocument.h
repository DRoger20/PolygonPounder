#pragma once

#include "Core/Json.h"
#include "Core/Material.h"
#include "Editor/GraphMenu.h"
#include "Editor/MaterialGraph.h"
#include "Editor/MaterialShader.h"
#include "Editor/NodeGraph.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// What the Material Editor does to materials, without its window.

/** What is in a .material file: a graph of its own, or other values for the parameters of another material. */
using FMaterialDocument = std::variant<FMaterialGraph, FMaterialChild>;

/**
 * Reads a document of either kind. Nothing, with the reason in OutError, if it is none. Nodes of a graph without any
 * places get some.
 */
std::optional<FMaterialDocument>
ReadMaterialDocument(const FJson& Json, std::vector<std::string>& OutWarnings, std::string& OutError);
std::optional<FMaterialDocument>
LoadMaterialDocument(const std::filesystem::path& File, std::vector<std::string>& OutWarnings, std::string& OutError);
FJson WriteMaterialDocument(const FMaterialDocument& Document);

/** What a new material is: a grey surface whose colour and roughness are parameters. */
FMaterialGraph MakeNewMaterial();

/** A graph as the canvas draws it. The Material node has the id 0 there too. */
FGraphContent MakeMaterialContent(const FMaterialGraph& Graph, std::span<const FMaterialProblem> Problems);

/** The nodes that can be added, in the order of GetMaterialNodeTypes. */
std::vector<FGraphMenuItem> MakeMaterialMenu();

/**
 * Adds a node, and connects it to the pin that its menu was opened from, if it has an input or output that fits.
 * Returns its id.
 */
uint32 AddMaterialNode(FMaterialGraph& Graph,
					   const FMaterialNodeType& Type,
					   const glm::vec2& Position,
					   const std::optional<FGraphPinRef>& From);

/** Nodes as text, with the connections between them; those of other nodes are left out. Empty without nodes. */
std::string CopyMaterialNodes(const FMaterialGraph& Graph, std::span<const uint32> Nodes);
/**
 * Adds the nodes of such a text with their upper left corner at a place. Returns their ids, none if the text is not
 * one.
 */
std::vector<uint32> PasteMaterialNodes(FMaterialGraph& Graph, std::string_view Text, const glm::vec2& Position);

/** Numbers as short as they can be: "0.5" or "1, 0.25, 0". */
std::string FormatMaterialNumbers(const glm::vec4& Numbers, uint32 NumComponents);
