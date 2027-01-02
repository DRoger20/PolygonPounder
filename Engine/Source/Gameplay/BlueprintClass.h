#pragma once

#include "Gameplay/Blueprint.h"
#include "Gameplay/BlueprintNodes.h"
#include "Gameplay/Object.h"
#include "Gameplay/ValueType.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class FClassRegistry;

/** What is wrong with a Blueprint, and at which of its nodes; 0 for none of them. */
struct FBlueprintProblem
{
	uint32 Node = 0;
	std::string Message;

	bool operator==(const FBlueprintProblem&) const = default;
};

/** Whether a class can be the parent of a Blueprint: an actor, a component of one or the game instance. */
bool CanBlueprintsDeriveFrom(const UClass& Class);

/** What is in a variable or flows out of a node: one value, or those of a list. */
struct FBlueprintValue
{
	FDynamicValue Value = false;
	std::vector<FDynamicValue> List;
};

/** An input of a node, without those that only say when. */
struct FCompiledInput
{
	/** The node that it comes from, an index, or -1 for Constant. */
	int32 Node = -1;
	/** Among all outputs of the graph. */
	size_t Output = 0;
	FValueType From;
	FValueType Type;
	FBlueprintValue Constant;
	bool bSelf = false;

	bool IsConnected() const { return Node >= 0; }
};

/** Where a node goes on. */
struct FCompiledExit
{
	int32 Node = -1;
	/** Which of its ways in. */
	size_t Entry = 0;
};

/** A node that is ready to run: all that it names was looked up. */
struct FCompiledNode
{
	const FBlueprintNodeType* Type = nullptr;
	uint32 Id = 0;
	std::string Title;
	/** Whether it runs when its outputs are asked for. */
	bool bPure = false;
	/** One that does not fit together does nothing, and nothing after it happens. */
	bool bBroken = false;
	std::vector<FCompiledInput> Inputs;
	std::vector<FCompiledExit> Exits;
	/** Among all outputs of the graph. */
	size_t FirstOutput = 0;
	size_t NumOutputs = 0;
	/** In the order of FBlueprintNodeType::Settings. */
	std::vector<std::string> Settings;
	/** What the settings name. */
	const UClass* Class = nullptr;
	const FClassFunction* Function = nullptr;
	const FClassProperty* Property = nullptr;
	const FComponentTypeInfo* Component = nullptr;
	const FPropertyInfo* ComponentProperty = nullptr;
};

/**
 * The class that a Blueprint makes: its UClass, with the variables as properties and the events of its own as
 * functions, and its graph as its objects run it (FBlueprintInstance).
 */
class FBlueprintClass final : public IBlueprintClass
{
public:
	/**
	 * Makes the class with what others see of it. Parent is the class that the Blueprint derives from, which must live
	 * longer and can be one of another Blueprint. File is where it is in the project.
	 */
	FBlueprintClass(
		FBlueprint InBlueprint, std::string Name, std::string File, const UClass& Parent, IAssetResolver* Assets);
	~FBlueprintClass() override;

	/**
	 * Gets the graph ready, which can name the classes of other Blueprints: once all of them are in the context. What
	 * is wrong is in GetProblems.
	 */
	void Compile(const FBlueprintContext& Context);

	const UClass& GetClass() const { return *Class; }
	const FBlueprint& GetBlueprint() const { return Blueprint; }
	/** Null if the class it derives from is C++. */
	const FBlueprintClass* GetParent() const { return ParentBlueprint; }
	const std::vector<FBlueprintProblem>& GetProblems() const { return Problems; }

	const std::vector<FCompiledNode>& GetNodes() const { return Nodes; }
	/** The nodes of an event, by the name of the kind of node, or the one of a CustomEvent or NativeEvent. */
	const std::vector<size_t>& FindEvent(std::string_view Name) const;
	/** Those that look at the player's input each frame. */
	const std::vector<size_t>& GetInputNodes() const { return InputNodes; }
	const std::vector<FBlueprintValue>& GetOutputDefaults() const { return Outputs; }
	const std::vector<FBlueprintValue>& GetVariableDefaults() const { return Variables; }
	/** The variable's place among this class's own, or -1. */
	int32 FindVariable(std::string_view Name) const;

	std::unique_ptr<IBlueprintInstance> MakeInstance(UObject& Object) const override;
	void ApplyDefaults(UObject& Object) const override;

private:
	void CompileNode(size_t Index, const std::vector<FBlueprintPins>& Pins, const FBlueprintContext& Context);
	void FindWhatNodeNames(FCompiledNode& Node, const FBlueprintContext& Context);
	void FindCircles();
	void Report(uint32 Node, std::string Message) { Problems.push_back({Node, std::move(Message)}); }

	FBlueprint Blueprint;
	const FBlueprintClass* ParentBlueprint;
	/** Those that the Blueprint was compiled with. */
	const FClassRegistry* KnownClasses = nullptr;
	std::unique_ptr<UClass> Class;
	std::vector<FBlueprintValue> Variables;
	/** Other values for the parent's properties. */
	std::vector<std::pair<const FClassProperty*, FDynamicValue>> Defaults;
	std::vector<FCompiledNode> Nodes;
	std::vector<FBlueprintValue> Outputs;
	std::map<std::string, std::vector<size_t>, std::less<>> Events;
	std::vector<size_t> InputNodes;
	std::vector<FBlueprintProblem> Problems;
	/** How many of them the constructor has found, which stay when the graph is compiled again. */
	size_t NumOwnProblems = 0;
};

/**
 * Checks a Blueprint as the Blueprint Editor has it, which need not be saved yet: what is wrong with it. Context has
 * the classes of the project, which may have an older version of this one.
 */
std::vector<FBlueprintProblem> CheckBlueprint(const FBlueprint& Blueprint, const FBlueprintContext& Context);

/** The Blueprints of a project, and their classes. */
class FBlueprintLibrary
{
public:
	struct FFile
	{
		/** As a path in the project. */
		std::string Reference;
		std::string ClassName;
		/** Null if no class could be made of it; Problems say why. */
		std::unique_ptr<FBlueprintClass> Class;
		std::vector<FBlueprintProblem> Problems;
	};

	/**
	 * Reads all .blueprint files in a project's folder and adds their classes to those there are. What is wrong is
	 * logged, and the rest works. The registries must live longer, and the classes there are may not go before Unload.
	 */
	void Load(const std::filesystem::path& Root,
			  FClassRegistry& Classes,
			  const FTypeRegistry* Types,
			  IAssetResolver* Assets);
	/** Takes their classes away again. No object of them may be left. */
	void Unload(FClassRegistry& Classes);

	const std::vector<FFile>& GetFiles() const { return Files; }
	/** The one of a class, or null. */
	const FFile* FindFile(std::string_view ClassName) const;

private:
	std::vector<FFile> Files;
};
