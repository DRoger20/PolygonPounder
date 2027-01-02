#include "Editor/AgentApi.h"

#include "Core/PathUtf8.h"
#include "Core/SceneSerializer.h"
#include "Editor/AgentArguments.h"
#include "Editor/BlueprintDocument.h"
#include "Editor/Editor.h"
#include "Gameplay/BlueprintClass.h"
#include "Gameplay/BlueprintNodes.h"
#include "Gameplay/ClassRegistry.h"

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

using namespace AgentArguments;

namespace
{
/** A pin, a variable or a parameter: its name and its type, and what it is where nothing else is said. */
FJson DescribeValue(const std::string& Name, const FValueType& Type, const FDynamicValue& Default, bool bWithDefault)
{
	FJson Result{{"Name", Name}, {"Type", Type.Kind == EValueKind::Exec ? "Exec" : LexToString(Type)}};
	const bool bHasDefault = Type.Kind != EValueKind::Exec && Type.Kind != EValueKind::Actor &&
							 Type.Kind != EValueKind::Asset && !Type.bList;
	if (bWithDefault && bHasDefault)
	{
		Result["Default"] = SaveValue(Default, nullptr);
	}
	return Result;
}

FJson DescribePins(const std::vector<FBlueprintPin>& Pins, bool bInputs)
{
	FJson Result = FJson::array();
	for (const FBlueprintPin& Pin : Pins)
	{
		FJson Described = DescribeValue(Pin.Name, Pin.Type, Pin.Default, bInputs);
		if (Pin.bSelf)
		{
			Described["Default"] = "Self";
		}
		if (!Pin.Tooltip.empty())
		{
			Described["Description"] = Pin.Tooltip;
		}
		Result.push_back(std::move(Described));
	}
	return Result;
}

const char* LexToString(EBlueprintNodeUse Use)
{
	switch (Use)
	{
		case EBlueprintNodeUse::Event:
			return "Event";
		case EBlueprintNodeUse::Action:
			return "Action";
		case EBlueprintNodeUse::Flow:
			return "Flow";
		case EBlueprintNodeUse::Pure:
			break;
	}
	return "Pure";
}

FJson DescribeNode(const FBlueprintNodeType& Type)
{
	FJson Result{{"Type", Type.Name},
				 {"Category", Type.Category},
				 {"Description", Type.Tooltip},
				 {"Use", LexToString(Type.Use)}};
	for (const FBlueprintSettingType& Setting : Type.Settings)
	{
		FJson Described{{"Name", Setting.Name}, {"Description", Setting.Tooltip}};
		if (*Setting.Default != '\0')
		{
			Described["Default"] = Setting.Default;
		}
		if (*Setting.Choices != '\0')
		{
			Described["Choices"] = Setting.Choices;
		}
		Result["Settings"].push_back(std::move(Described));
	}
	if (!Type.Inputs.empty())
	{
		Result["Inputs"] = DescribePins(Type.Inputs, true);
	}
	if (!Type.Outputs.empty())
	{
		Result["Outputs"] = DescribePins(Type.Outputs, false);
	}
	if (Type.AddPins != nullptr)
	{
		Result["MorePins"] = "Its settings say which";
	}
	return Result;
}

/** What is wrong with a Blueprint, as texts that name the nodes. */
std::vector<std::string> FormatProblems(const FBlueprint& Blueprint, const std::vector<FBlueprintProblem>& Problems)
{
	std::vector<std::string> Texts;
	for (const FBlueprintProblem& Problem : Problems)
	{
		const FBlueprintNode* const Node = Blueprint.FindNode(Problem.Node);
		Texts.push_back(Node == nullptr ? Problem.Message
										: "Node " + std::to_string(Node->Id) + " (" + GetBlueprintNodeTitle(*Node) +
											  "): " + Problem.Message);
	}
	return Texts;
}

bool ReadBlueprintPath(FAgentCall& Call, std::string& OutReference)
{
	std::string Path;
	if (!ReadString(Call, "Path", Path, true))
	{
		return false;
	}
	const std::optional<std::string> Reference = FAssetManager::NormalizeReference(Path);
	if (!Reference || !Reference->ends_with(BlueprintFileSuffix))
	{
		return Call.Fail("\"" + Path + "\" is not the path of a " + BlueprintFileSuffix + " file inside the project");
	}
	OutReference = *Reference;
	return true;
}

FBlueprintContext MakeContext(FEditor& Editor, const std::string& Reference)
{
	return {&Editor.GetGameplay().GetClasses(),
			&Editor.GetTypes(),
			&Editor.GetAssets(),
			GetBlueprintClassName(PathFromUtf8(Reference))};
}
} // namespace

void FAgentApi::DescribeForBlueprints(const UClass& Class, FJson& Result)
{
	FJson Functions = FJson::array();
	FJson Events = FJson::array();
	for (const FClassFunction* const Function : Class.GetFunctions())
	{
		const bool bCallable = Function->HasFlag(EClassFunctionFlags::Callable);
		if (!bCallable && !Function->HasFlag(EClassFunctionFlags::Event))
		{
			continue;
		}
		FJson Described{{"Name", Function->Name}, {"Description", Function->Description}};
		for (const FFunctionParameter& Parameter : Function->Parameters)
		{
			Described["Parameters"].push_back(
				DescribeValue(Parameter.Name, Parameter.Type, ToTypedValue(Parameter.Default), bCallable));
		}
		if (Function->Result)
		{
			Described["Result"] = LexToString(*Function->Result);
		}
		if (Function->HasFlag(EClassFunctionFlags::Pure))
		{
			Described["Pure"] = true;
		}
		(bCallable ? Functions : Events).push_back(std::move(Described));
	}
	FJson Variables = FJson::array();
	for (const FClassProperty* const Property : Class.GetProperties())
	{
		if (Property->CanBlueprintsRead())
		{
			FJson Described = DescribeValue(Property->Name, Property->Type, {}, false);
			Described["Description"] = Property->Description;
			if (!Property->CanBlueprintsWrite())
			{
				Described["ReadOnly"] = true;
			}
			Variables.push_back(std::move(Described));
		}
	}
	Result["Functions"] = std::move(Functions);
	Result["Events"] = std::move(Events);
	Result["Variables"] = std::move(Variables);
}

// ---- Commands: Blueprints ----

void FAgentApi::AddBlueprintCommands()
{
	Add("ListBlueprintNodes",
		"The nodes that the graph of a Blueprint can be made of (SaveBlueprint), by category: their settings, inputs "
		"and outputs. An Event begins what follows it. An Action is entered, does one thing and goes on with Then. "
		"Flow nodes have ways in and out of their own (pins of the type Exec). Pure ones only give values, and are "
		"never in a Then. DescribeClass has what Call, GetVariable, SetVariable and NativeEvent can name",
		Arguments({{"Category", Property("string", "Only those of this category, such as \"Flow\"")}}),
		false,
		[](FAgentCall& Call)
		{
			std::string Category;
			if (!ReadString(Call, "Category", Category, false))
			{
				return false;
			}
			FJson Nodes = FJson::array();
			for (const FBlueprintNodeType& Type : GetBlueprintNodeTypes())
			{
				if (Category.empty() || Category == Type.Category)
				{
					Nodes.push_back(DescribeNode(Type));
				}
			}
			if (Nodes.empty())
			{
				return Call.Fail("There is no category \"" + Category + "\"");
			}
			Call.Result["Nodes"] = std::move(Nodes);
			return true;
		});

	Add("GetBlueprint",
		"Reads a Blueprint of the project: its document, as SaveBlueprint takes it, the class that it makes, and what "
		"is wrong with it",
		Arguments({{"Path", Property("string", "The file, relative to the project folder")}}, {"Path"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Reference;
			if (!ReadBlueprintPath(Call, Reference))
			{
				return false;
			}
			std::string Error;
			const std::optional<FBlueprint> Blueprint = LoadBlueprint(ResolvePath(Reference), Call.Warnings, Error);
			if (!Blueprint)
			{
				return Call.Fail("Cannot read \"" + Reference + "\": " + Error);
			}
			const FBlueprintContext Context = MakeContext(Editor, Reference);
			Call.Result["Class"] = Context.ClassName;
			Call.Result["Blueprint"] = WriteBlueprint(*Blueprint);
			Call.Result["Problems"] = FormatProblems(*Blueprint, CheckBlueprint(*Blueprint, Context));
			return true;
		});

	Add("SaveBlueprint",
		"Writes a Blueprint (folders are created), in place of the one that is there: a class named after its file, "
		"which entities run as they do C++ classes ({\"Actor\": {\"Classes\": [{\"Class\": \"Lift\"}]}}), at once or, "
		"while the game plays, once it stops. It derives from Parent, and a graph of nodes says what happens "
		"when, such as "
		"{\"Parent\": \"Actor\", \"Variables\": [{\"Name\": \"Speed\", \"Type\": \"Float\", \"Default\": 2, "
		"\"Editable\": true}], \"Nodes\": ["
		"{\"Id\": 1, \"Type\": \"Tick\", \"Then\": \"2\"}, "
		"{\"Id\": 2, \"Type\": \"Call\", \"Class\": \"Actor\", \"Function\": \"AddActorWorldOffset\", \"Inputs\": "
		"{\"Offset\": \"3\"}}, "
		"{\"Id\": 3, \"Type\": \"MakeVector\", \"Inputs\": {\"Y\": \"4\"}}, "
		"{\"Id\": 4, \"Type\": \"Multiply\", \"Inputs\": {\"A\": \"5\", \"B\": \"1.DeltaSeconds\"}}, "
		"{\"Id\": 5, \"Type\": \"GetVariable\", \"Variable\": \"Speed\"}]}. "
		"Inputs are what comes from other nodes (\"node\" or \"node.output\"), Values what stays the same "
		"({\"X\": 0.5}), Then the node that is next (\"2\", or {\"True\": \"2\", \"False\": \"5\"} where there are "
		"several ways out), and all else a node's settings. Defaults has other values for the parent's properties. "
		"ListBlueprintNodes has all nodes; without a Position [x, y] they are arranged for the Blueprint Editor. "
		"What is wrong with nodes comes as warnings, and those do nothing until it is put right",
		Arguments({{"Path",
					Property("string",
							 "Where to save, relative to the project folder, such as \"Blueprints/Lift.blueprint\"")},
				   {"Blueprint", Property("object", "The Blueprint")}},
				  {"Path", "Blueprint"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Reference;
			if (!ReadBlueprintPath(Call, Reference))
			{
				return false;
			}
			const FBlueprintContext Context = MakeContext(Editor, Reference);
			if (const std::string Problem = CheckBlueprintName(Context.ClassName); !Problem.empty())
			{
				return Call.Fail("\"" + Context.ClassName + "\" cannot be the name of its class: " + Problem);
			}
			const UClass* const Existing = Context.Classes->Find(Context.ClassName);
			if (Existing != nullptr && Existing->GetHeader() != Reference)
			{
				return Call.Fail("There is a class called " + Context.ClassName + " already, in " +
								 Existing->GetHeader());
			}
			const FJson* const Given = FindArgument(Call.Args, "Blueprint");
			if (Given == nullptr || !Given->is_object())
			{
				return Call.Fail("\"Blueprint\" must be an object");
			}
			FJson Json{{"Format", FBlueprint::FormatName}, {"Version", FBlueprint::FormatVersion}};
			Json.update(*Given);
			std::string Error;
			std::optional<FBlueprint> Blueprint = ReadBlueprint(Json, Call.Warnings, Error);
			if (!Blueprint)
			{
				return Call.Fail("\"Blueprint\": " + Error);
			}
			const UClass* const Parent = Context.Classes->Find(Blueprint->Parent);
			const std::vector<FBlueprintProblem> Problems = CheckBlueprint(*Blueprint, Context);
			const bool bIsItsOwnParent = Parent != nullptr && Existing != nullptr && Parent->IsChildOf(Existing);
			if (Parent == nullptr || !CanBlueprintsDeriveFrom(*Parent) || bIsItsOwnParent)
			{
				return Call.Fail(Problems.front().Message);
			}
			for (std::string& Problem : FormatProblems(*Blueprint, Problems))
			{
				Call.Warnings.push_back(std::move(Problem));
			}
			ArrangeBlueprint(*Blueprint, Context);
			const std::filesystem::path File = ResolvePath(Reference);
			std::error_code FolderError;
			std::filesystem::create_directories(File.parent_path(), FolderError);
			if (FolderError || !SaveJsonFile(File, WriteBlueprint(*Blueprint)))
			{
				return Call.Fail("Cannot write \"" + PathToUtf8(File) + "\"");
			}
			Call.Result["Blueprint"] = Reference;
			Call.Result["Class"] = Context.ClassName;
			Editor.GetGameplay().ReloadBlueprints(Editor.IsPlaying());
			Editor.GetContentBrowser().Refresh();
			return true;
		});
}
