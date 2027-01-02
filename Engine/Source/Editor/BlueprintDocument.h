#pragma once

#include "Core/Json.h"
#include "Editor/GraphMenu.h"
#include "Editor/NodeGraph.h"
#include "Gameplay/Blueprint.h"
#include "Gameplay/BlueprintClass.h"
#include "Gameplay/BlueprintNodes.h"

#include <glm/glm.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct FProjectInput;

// What the Blueprint Editor does to Blueprints, without its window.

/** What a new Blueprint is: an actor with the two events that most begin with, and nothing after them. */
FBlueprint MakeNewBlueprint();

/** A graph as the canvas draws it, with what is wrong at its nodes. */
FGraphContent MakeBlueprintContent(const FBlueprint& Blueprint,
								   const FBlueprintContext& Context,
								   std::span<const FBlueprintProblem> Problems);

/** Gives the nodes of a graph places if all of them have the same, as in one that an agent wrote. */
void ArrangeBlueprint(FBlueprint& Blueprint, const FBlueprintContext& Context);

/**
 * Connects an output and an input, in place of what the input was given before, or of where the way out led. Returns
 * why they cannot be connected, or an empty text.
 */
std::string ConnectBlueprintPins(FBlueprint& Blueprint, const FBlueprintContext& Context, const FGraphLink& Link);
/** Takes all lines of a pin away. */
void BreakBlueprintPin(FBlueprint& Blueprint, const FBlueprintContext& Context, const FGraphPinRef& Pin);
/** Removes a node and the lines to it. */
void RemoveBlueprintNode(FBlueprint& Blueprint, uint32 Id);

/** A node that can be added, and how the menu shows it. */
struct FBlueprintMenuEntry
{
	FGraphMenuItem Item;
	/** With its settings, and no id yet. */
	FBlueprintNode Node;
};

/**
 * The nodes that can be added: every kind there is, the variables and events of the Blueprint and of what it derives
 * from, and the functions and properties of all classes. With From, a pin that a line was dragged from, only those that
 * can be connected to it.
 */
std::vector<FBlueprintMenuEntry> MakeBlueprintMenu(const FBlueprint& Blueprint,
												   const FBlueprintContext& Context,
												   const std::optional<FGraphPinRef>& From = std::nullopt);

/**
 * Adds a node, and connects it to the pin that its menu was opened from if one of its own fits. An event of one's own
 * gets a name that no other has. Returns its id.
 */
uint32 AddBlueprintNode(FBlueprint& Blueprint,
						const FBlueprintContext& Context,
						FBlueprintNode Node,
						const glm::vec2& Position,
						const std::optional<FGraphPinRef>& From = std::nullopt);

/** Nodes as text, with the connections between them; those to other nodes are left out. Empty without nodes. */
std::string CopyBlueprintNodes(const FBlueprint& Blueprint, std::span<const uint32> Nodes);
/**
 * Adds the nodes of such a text with their upper left corner at a place. Returns their ids, none if the text is not
 * one.
 */
std::vector<uint32> PasteBlueprintNodes(FBlueprint& Blueprint, std::string_view Text, const glm::vec2& Position);
/** Adds copies of nodes a little below them, and returns their ids. */
std::vector<uint32> DuplicateBlueprintNodes(FBlueprint& Blueprint, std::span<const uint32> Nodes);

/**
 * Gives a setting of a node another value. What the node had for pins that it has no longer goes with them, and so do
 * the lines to those.
 */
void SetBlueprintSetting(FBlueprint& Blueprint,
						 const FBlueprintContext& Context,
						 uint32 Node,
						 const std::string& Setting,
						 const std::string& Value);
/** Removes what leads to or from pins that a node does not have, or is for them. */
void RemoveLostPins(FBlueprint& Blueprint, const FBlueprintContext& Context, uint32 Node);

/** What a setting of a node can name, in order. Empty for a text that can be anything. */
std::vector<std::string> ListBlueprintChoices(const FBlueprint& Blueprint,
											  const FBlueprintContext& Context,
											  const FProjectInput& Input,
											  const FBlueprintNode& Node,
											  const FBlueprintSettingType& Setting);

/** Names that variables and events can have beside those there are: Base, "Base2" and so on. */
std::string MakeBlueprintName(const FBlueprint& Blueprint, const std::string& Base);

/** Give a variable or an event of the Blueprint's own another name, also in the nodes that name it. */
void RenameBlueprintVariable(FBlueprint& Blueprint, const std::string& Name, const std::string& NewName);
void RenameBlueprintEvent(FBlueprint& Blueprint, const std::string& Name, const std::string& NewName);
/** The same for something that an event of its own, a node, is given. */
void RenameBlueprintParameter(FBlueprint& Blueprint, uint32 Event, size_t Index, const std::string& NewName);

/** The nodes that run an event of the Blueprint's own. */
std::vector<uint32> FindBlueprintCalls(const FBlueprint& Blueprint, const std::string& Event);

/** The colour that a type has for pins and variables. */
ImU32 GetBlueprintTypeColor(const FValueType& Type);

/** A value as files have it, as short as it can be: "0.5", "1, 0.25, 0", "Sounds/Step.wav". */
std::string FormatBlueprintValue(const FJson& Value);
