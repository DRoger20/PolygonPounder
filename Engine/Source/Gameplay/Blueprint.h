#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"
#include "Gameplay/ValueType.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Classes that are made in the Blueprint Editor rather than in C++, after Unreal's: a .blueprint file says which class
// it derives from, its variables, and as a graph of nodes what happens when. This is what such a file has. What becomes
// of it is in BlueprintClass.h, and the nodes there are in BlueprintNodes.h.
//
//     {
//         "Format": "PolygonPounderBlueprint", "Version": 1,
//         "Parent": "Pawn",
//         "Description": "Goes up and down",
//         "Defaults": { "AutoPossessPlayer": true },
//         "Variables": [ { "Name": "Height", "Type": "Float", "Default": 2, "Editable": true } ],
//         "Nodes": [
//             { "Id": 1, "Type": "Tick", "Position": [0, 0], "Then": "2" },
//             { "Id": 2, "Type": "Call", "Class": "Actor", "Function": "AddActorWorldOffset",
//               "Inputs": { "Offset": "3.Result" } },
//             { "Id": 3, "Type": "MakeVector", "Inputs": { "Y": "1.DeltaSeconds" }, "Values": { "X": 0.5 } }
//         ]
//     }
//
// What a node is given comes from other nodes (Inputs: "3.Result", or "3" for a node's first output) or stays the same
// (Values, as scene files write them). Then is the node that is next: "2", or "7.Reverse" for one that can be entered
// in several ways; a node that goes on in several ways has an object there, { "True": "2", "False": "5" }. Whatever
// else a node has, such as Class and Function here, are its settings, which are texts.

inline constexpr const char* BlueprintFileSuffix = ".blueprint";

/** One end of a connection, or none. */
struct FBlueprintLink
{
	uint32 Node = 0;
	/** The name of its pin; empty for the first one that fits. */
	std::string Pin;

	bool operator==(const FBlueprintLink&) const = default;
};

/** What an event of one's own is given. */
struct FBlueprintParameter
{
	std::string Name;
	FValueType Type;

	bool operator==(const FBlueprintParameter&) const = default;
};

struct FBlueprintVariable
{
	std::string Name;
	FValueType Type;
	/** What it begins as, as scene files write values; null for what MakeDefaultValue says. */
	FJson Default;
	/** Whether the editor shows it for each entity, as EditAnywhere does. */
	bool bEditable = false;
	std::string Description;

	bool operator==(const FBlueprintVariable&) const = default;
};

struct FBlueprintNode
{
	/** Not 0, and its own in the graph. */
	uint32 Id = 0;
	/** FBlueprintNodeType::Name. */
	std::string Type;
	glm::vec2 Position{0.0f};
	std::map<std::string, std::string> Settings;
	/** By the names of its inputs: what comes from other nodes, and what stays the same where nothing does. */
	std::map<std::string, FBlueprintLink> Inputs;
	std::map<std::string, FJson> Values;
	/** By the names of its ways out. */
	std::map<std::string, FBlueprintLink> Then;
	/** Of a CustomEvent. */
	std::vector<FBlueprintParameter> Parameters;

	/** Empty if it has none of that name. */
	const std::string& GetSetting(std::string_view Name) const;

	bool operator==(const FBlueprintNode&) const = default;
};

struct FBlueprint
{
	/** The class it derives from, as scenes write it: one of the engine's, the game's, or another Blueprint. */
	std::string Parent = "Actor";
	std::string Description;
	/** Other values for the editable properties of the parent. */
	std::map<std::string, FJson> Defaults;
	std::vector<FBlueprintVariable> Variables;
	std::vector<FBlueprintNode> Nodes;

	FBlueprintNode* FindNode(uint32 Id);
	const FBlueprintNode* FindNode(uint32 Id) const;
	const FBlueprintVariable* FindVariable(std::string_view Name) const;
	/** The CustomEvent of that name, or null. */
	const FBlueprintNode* FindCustomEvent(std::string_view Name) const;
	uint32 MakeNodeId() const;

	bool operator==(const FBlueprint&) const = default;

	static constexpr const char* FormatName = "PolygonPounderBlueprint";
	static constexpr int32 FormatVersion = 1;
};

/**
 * Reads what a file has. Nothing, with the reason in OutError, if it is no Blueprint. What is wrong with parts of it
 * goes to OutWarnings, and those are left out.
 */
std::optional<FBlueprint>
ReadBlueprint(const FJson& Json, std::vector<std::string>& OutWarnings, std::string& OutError);
std::optional<FBlueprint>
LoadBlueprint(const std::filesystem::path& File, std::vector<std::string>& OutWarnings, std::string& OutError);
FJson WriteBlueprint(const FBlueprint& Blueprint);

/** Why a class, a variable or an event cannot have a name, or an empty text: names are letters, digits and "_". */
std::string CheckBlueprintName(std::string_view Name);

/** The name of the class that a file makes, which is the file's: "Door" for "Blueprints/Door.blueprint". */
std::string GetBlueprintClassName(const std::filesystem::path& File);
