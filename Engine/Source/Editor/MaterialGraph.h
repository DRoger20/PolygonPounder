#pragma once

#include "Core/Json.h"
#include "Core/Material.h"

#include <glm/glm.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * A material as a graph of nodes, after Unreal's Material Editor: each node works something out for the pixel that is
 * drawn, from what is connected to its inputs, and the Material node says what the surface is like there.
 *
 * In a .material file (see Core/Material.h) it looks like this. An input is what it is connected to, "node" or
 * "node.output", or numbers of its own; one that is missing has its default.
 *
 *   { "Format": "PolygonPounderMaterial", "Version": 1,
 *     "AlphaMode": "Opaque", "Shading": "DefaultLit", "TwoSided": false, "AlphaCutoff": 0.5,
 *     "Material": { "Position": [600, 0], "Inputs": { "BaseColor": "2.RGB", "Roughness": 0.4 } },
 *     "Nodes": [
 *       { "Id": 1, "Type": "TextureCoordinate", "Position": [0, 0], "UTiling": 4, "VTiling": 4 },
 *       { "Id": 2, "Type": "TextureSample", "Position": [300, 0], "Texture": "Textures/Bricks.png",
 *         "Inputs": { "UV": "1" } } ] }
 */

/** Something that flows into a node. */
struct FMaterialInputType
{
	const char* Name = "";
	/** How many numbers it takes, 1 to 4. 0: as many as it gets, and all such inputs of a node as many as the others.
	 */
	uint32 NumComponents = 0;
	/** What it is when nothing is connected and it has no numbers of its own. */
	float Default = 0.0f;
	/** That as shader code, if it is no plain number. */
	const char* DefaultCode = nullptr;
	/** What to call that. */
	const char* DefaultName = nullptr;
};

/** Something that a node gives. */
struct FMaterialOutputType
{
	/** The first output of a node may have none. */
	const char* Name = "";
	/** 0: as many as the inputs that take any number. */
	uint32 NumComponents = 0;
	/** Shader code. {Name} is an input or a property, {Node} what the node's Setup made. */
	const char* Code = "";
};

enum class EMaterialPropertyType : uint8
{
	/** Numbers, as many as NumComponents says. */
	Numbers,
	/** The same, shown as a colour. */
	Color,
	Bool,
	/** One of Choices. */
	Choice,
	Text,
	/** The path of a texture. */
	Texture,
};

/** Something about a node that is set, not connected. */
struct FMaterialPropertyType
{
	const char* Name = "";
	EMaterialPropertyType Type = EMaterialPropertyType::Numbers;
	uint32 NumComponents = 1;
	glm::vec4 Default{0.0f};
	const char* Tooltip = "";
	/** Separated by commas; the first one is the default. */
	const char* Choices = "";
	/** Whether it is a part of the shader's code. Others are read from memory, so that changing them is quick. */
	bool bCompiledIn = false;
};

struct FMaterialNodeType
{
	/** In files. */
	const char* Name = "";
	/** For people. */
	const char* Title = "";
	const char* Category = "";
	const char* Tooltip = "";
	std::vector<FMaterialInputType> Inputs;
	std::vector<FMaterialOutputType> Outputs;
	std::vector<FMaterialPropertyType> Properties;
	/** Shader code for something that the outputs share, which they know as {Node}; null for nothing. */
	const char* Setup = nullptr;

	const FMaterialInputType* FindInput(std::string_view InputName) const;
	const FMaterialOutputType* FindOutput(std::string_view OutputName) const;
	const FMaterialPropertyType* FindProperty(std::string_view PropertyName) const;
};

/** All nodes that there are, by category, without the Material node. */
const std::vector<FMaterialNodeType>& GetMaterialNodeTypes();
/** Null if there is none of that name. */
const FMaterialNodeType* FindMaterialNodeType(std::string_view Name);
/** The node that everything leads to. */
const FMaterialNodeType& GetMaterialSurfaceType();

/** What is connected to an input, or the numbers it has instead, or nothing. */
struct FMaterialInput
{
	/** 0 if nothing is connected. */
	uint32 Node = 0;
	std::string Output;
	/** How many numbers it has of its own, 0 for none. */
	uint32 NumComponents = 0;
	glm::vec4 Numbers{0.0f};

	bool operator==(const FMaterialInput&) const = default;
};

struct FMaterialNode
{
	/** Not 0, but for the Material node. */
	uint32 Id = 0;
	const FMaterialNodeType* Type = nullptr;
	/** Of its upper left corner in the editor. */
	glm::vec2 Position{0.0f};
	/** Only those that something is connected to or that have numbers. */
	std::map<std::string, FMaterialInput, std::less<>> Inputs;
	/** Only those that are not the default. */
	FMaterialParameters Properties;

	/** What a property is, the default if nothing else. */
	glm::vec4 GetNumbers(std::string_view Property) const;
	std::string GetText(std::string_view Property) const;
	/** Gives a property that the type has another value, which has to be of its kind. */
	void SetProperty(std::string_view Property, FMaterialParameter Value);
	/** Its title, with its parameter's name if it has one, and its id, for messages: "Multiply (node 4)". */
	std::string Describe() const;

	bool operator==(const FMaterialNode&) const = default;
};

struct FMaterialGraph
{
	EAlphaMode AlphaMode = EAlphaMode::Opaque;
	EMaterialShading Shading = EMaterialShading::DefaultLit;
	float AlphaCutoff = 0.5f;
	bool bTwoSided = false;
	/** The Material node. */
	FMaterialNode Surface;
	std::vector<FMaterialNode> Nodes;

	FMaterialGraph();

	/** Also the Material node, as 0; null if there is none. */
	FMaterialNode* FindNode(uint32 Id);
	const FMaterialNode* FindNode(uint32 Id) const;

	/** Returns the new node's id. */
	uint32 AddNode(const FMaterialNodeType& Type, const glm::vec2& Position);
	/** With all connections to it. The Material node cannot be removed. */
	void RemoveNode(uint32 Id);

	/**
	 * Connects a node's output to another one's input, in place of what was connected there. False, with the reason,
	 * if there are no such nodes, output or input, or the node would depend on itself.
	 */
	bool Connect(uint32 From, std::string_view Output, uint32 To, std::string_view Input, std::string& OutError);
	void Disconnect(uint32 To, std::string_view Input);

	/** Whether what a node gives depends on another one, or is it. */
	bool DependsOn(uint32 Node, uint32 Other) const;

	bool operator==(const FMaterialGraph&) const = default;
};

/**
 * Reads a graph from a document. What cannot be used, such as nodes of a type that there is none of, connections that
 * lead nowhere or in a circle, and values of the wrong kind, is left out with a warning that names it. Nothing, with
 * the reason, if the document is no graph at all or ids are missing or given twice.
 */
std::optional<FMaterialGraph>
ReadMaterialGraph(const FJson& Document, std::vector<std::string>& OutWarnings, std::string& OutError);

FJson WriteMaterialGraph(const FMaterialGraph& Graph);

/** The names that alpha modes and shadings have in files, in their order. */
inline constexpr const char* MaterialAlphaModeNames[] = {"Opaque", "Cutout", "Blend"};
inline constexpr const char* MaterialShadingNames[] = {"DefaultLit", "Unlit"};
