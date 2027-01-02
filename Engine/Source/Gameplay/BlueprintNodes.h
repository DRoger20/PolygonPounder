#pragma once

#include "Gameplay/Blueprint.h"
#include "Gameplay/Object.h"
#include "Gameplay/ValueType.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FBlueprintCall;
class FClassRegistry;
class FTypeRegistry;
class IAssetResolver;
struct FClassFunction;
struct FClassProperty;
struct FComponentTypeInfo;

/** What a Blueprint works with, besides itself. */
struct FBlueprintContext
{
	/** The classes there are, which its parent is one of. */
	const FClassRegistry* Classes = nullptr;
	/** The components of entities. */
	const FTypeRegistry* Types = nullptr;
	/** Finds the assets that its values name. Without it, they are not looked for. */
	IAssetResolver* Assets = nullptr;
	/** The class that the Blueprint makes, so that it can name itself. */
	std::string ClassName;
};

/** When a node runs. */
enum class EBlueprintNodeUse : uint8
{
	/** Begins what follows it, when something happens. */
	Event,
	/** One step: it is entered, and goes on. */
	Action,
	/** Decides what comes next, with ways in and out of its own. */
	Flow,
	/** Whenever somebody asks for what it gives. It changes nothing. */
	Pure,
};

struct FBlueprintPin
{
	std::string Name;
	FValueType Type;
	/** For inputs: what it is while nothing is connected and the node says nothing else. */
	FDynamicValue Default = false;
	/** An input for an actor that is the Blueprint's own while nothing is connected. */
	bool bSelf = false;
	std::string Tooltip{};
};

/** What a setting of a node names, for the editor to offer. */
enum class EBlueprintSetting : uint8
{
	Text,
	/** One of the names in FBlueprintSettingType::Choices. */
	Choice,
	Variable,
	ListVariable,
	/** An event that the Blueprint has itself (CustomEvent). */
	CustomEvent,
	/** An event that the parent can have. */
	ParentEvent,
	/** A function of C++ that Blueprints can be told of (BlueprintImplementableEvent). */
	NativeEvent,
	Class,
	Function,
	Component,
	ComponentProperty,
	Action,
	Axis,
	Key,
};

struct FBlueprintSettingType
{
	const char* Name = "";
	EBlueprintSetting Type = EBlueprintSetting::Text;
	const char* Tooltip = "";
	/** What it is when the node says nothing. */
	const char* Default = "";
	/** With commas between them. */
	const char* Choices = "";
};

/** The pins of one node, which for some depend on its settings. */
struct FBlueprintPins
{
	std::vector<FBlueprintPin> Inputs;
	std::vector<FBlueprintPin> Outputs;
	/** What the settings name that is not there, such as a variable; empty if all is well. */
	std::string Problem;

	const FBlueprintPin* FindInput(std::string_view Name) const;
	const FBlueprintPin* FindOutput(std::string_view Name) const;
};

struct FBlueprintPinQuery
{
	const FBlueprint& Blueprint;
	const FBlueprintNode& Node;
	const FBlueprintContext& Context;
};

/** A kind of node. */
struct FBlueprintNodeType
{
	/** As files have it. */
	const char* Name = "";
	const char* Title = "";
	const char* Category = "";
	const char* Tooltip = "";
	EBlueprintNodeUse Use = EBlueprintNodeUse::Pure;
	/** Those that do not depend on the settings. Actions and events have their ways in and out besides. */
	std::vector<FBlueprintPin> Inputs{};
	std::vector<FBlueprintPin> Outputs{};
	/** What it does. An event without one goes on. */
	std::function<void(FBlueprintCall& Call)> Run{};
	std::vector<FBlueprintSettingType> Settings{};
	/** Adds the pins that do depend on them, or says what is wrong. */
	void (*AddPins)(const FBlueprintPinQuery& Query, FBlueprintPins& Pins) = nullptr;
	/** For nodes that go on for a while (FBlueprintCall::Continue): each frame, until it returns false. */
	bool (*Update)(FBlueprintCall& Call, float DeltaSeconds) = nullptr;
	/** For events that look each frame, also while the game is paused, whether they happen: the player's input. */
	bool bEachFrame = false;

	const FBlueprintSettingType* FindSetting(std::string_view SettingName) const;
};

/** Every kind of node, in the order of the menu. */
const std::vector<FBlueprintNodeType>& GetBlueprintNodeTypes();
/** Null if there is none of that name. */
const FBlueprintNodeType* FindBlueprintNodeType(std::string_view Name);

/** The names of the way into an action, and of the one out of it. */
inline constexpr const char* BlueprintEntryName = "Enter";
inline constexpr const char* BlueprintExitName = "Then";

/** The pins of a node. One of an unknown kind has none, which is its problem. */
FBlueprintPins
GetBlueprintPins(const FBlueprint& Blueprint, const FBlueprintNode& Node, const FBlueprintContext& Context);

/** A node's setting, or what it is without one. */
std::string GetBlueprintSetting(const FBlueprintNode& Node, std::string_view Name);

/** What is written on a node: "Get Health", "Jump (Character)". */
std::string GetBlueprintNodeTitle(const FBlueprintNode& Node);

/** A variable that nodes can name: one of the Blueprint's own, or a property of a class. */
struct FBlueprintVariableInfo
{
	FValueType Type;
	bool bCanSet = true;
	/** Null for the Blueprint's own. */
	const FClassProperty* Property = nullptr;
};

/** ClassName is empty for the Blueprint itself with what it has from its parent. Nothing, with the reason, if there is
 * none. */
std::optional<FBlueprintVariableInfo> FindBlueprintVariable(const FBlueprint& Blueprint,
															std::string_view ClassName,
															std::string_view Name,
															const FBlueprintContext& Context,
															std::string& OutError);

/** A function that nodes can call: an event of the Blueprint's own, or a function of a class. */
struct FBlueprintFunctionInfo
{
	std::vector<FFunctionParameter> Parameters;
	std::optional<FValueType> Result;
	bool bPure = false;
	/** Null for the Blueprint's own. */
	const FClassFunction* Function = nullptr;
};

std::optional<FBlueprintFunctionInfo> FindBlueprintFunction(const FBlueprint& Blueprint,
															std::string_view ClassName,
															std::string_view Name,
															const FBlueprintContext& Context,
															std::string& OutError);

/** What an event is given: one of the engine's ("Tick"), or one that the parent has. Nothing if there is none. */
std::optional<std::vector<FBlueprintParameter>>
FindParentEvent(const FBlueprint& Blueprint, std::string_view Name, const FBlueprintContext& Context);

/** Whether the objects of a class are found without saying where: there is one of them in the game. */
bool IsOnlyOneInGame(const UClass& Class);
