#include "Gameplay/BlueprintClass.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/ProjectFiles.h"
#include "Core/Reflection.h"
#include "Core/SceneSerializer.h"
#include "Gameplay/Actor.h"
#include "Gameplay/BlueprintInstance.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameInstance.h"

#include <algorithm>
#include <utility>

namespace
{
/** Reads a value of a type into OutValue, which has one. Returns what is wrong with it, or an empty text. */
std::string ReadValue(const FJson& Json, const FValueType& Type, IAssetResolver* Assets, FDynamicValue& OutValue)
{
	if (Type.Kind == EValueKind::Actor)
	{
		return Json.is_null() ? std::string() : "an actor cannot be written down: Find Actor finds one by its name";
	}
	if (Type.Kind == EValueKind::Asset && Assets == nullptr)
	{
		return Json.is_null() || Json.is_string() ? std::string() : "it must be the path of a file";
	}
	if (Type.Kind == EValueKind::Color && Json.is_array() && Json.size() == 3)
	{
		// Without its alpha, as the colours of lights are written.
		FJson Color = Json;
		Color.push_back(1.0f);
		return LoadValue(Color, OutValue, Assets);
	}
	return LoadValue(Json, OutValue, Assets);
}

std::string ReadValues(const FJson& Json, const FValueType& Type, IAssetResolver* Assets, FBlueprintValue& OutValue)
{
	OutValue.Value = MakeDefaultValue(Type);
	OutValue.List.clear();
	if (Json.is_null())
	{
		return {};
	}
	if (!Type.bList)
	{
		return ReadValue(Json, Type, Assets, OutValue.Value);
	}
	if (!Json.is_array())
	{
		return "it must be a list";
	}
	FValueType Element = Type;
	Element.bList = false;
	for (const FJson& Entry : Json)
	{
		FDynamicValue Value = MakeDefaultValue(Element);
		if (std::string Problem = ReadValue(Entry, Element, Assets, Value); !Problem.empty())
		{
			return Problem;
		}
		OutValue.List.push_back(std::move(Value));
	}
	return {};
}

bool HasSameType(const FDynamicValue& Value, const FDynamicValue& Example)
{
	const FAssetRef* const Asset = std::get_if<FAssetRef>(&Value);
	return Value.index() == Example.index() && (Asset == nullptr || Asset->Type == std::get<FAssetRef>(Example).Type);
}

/** What is wrong with a class as the parent of a Blueprint, or an empty text. */
std::string CheckParent(const UClass* Parent, const std::string& Name)
{
	if (Parent == nullptr)
	{
		return "there is no class called " + Name + " for it to derive from";
	}
	return CanBlueprintsDeriveFrom(*Parent)
			   ? std::string()
			   : "it cannot derive from " + Name + ": only from actors, actor components and the game instance";
}

const FBlueprintClass* FindBlueprintOf(const UClass& Class)
{
	return static_cast<const FBlueprintClass*>(Class.GetBlueprint());
}

/** The event that a node begins with, as CallEvent names it. */
std::string GetEventName(const FBlueprintNode& Node)
{
	if (Node.Type == "CustomEvent" || Node.Type == "NativeEvent")
	{
		return GetBlueprintSetting(Node, "Name");
	}
	return Node.Type;
}

/** The names of the pins that say when, and of those that have values. */
std::vector<const FBlueprintPin*> GetPins(const std::vector<FBlueprintPin>& Pins, bool bExec)
{
	std::vector<const FBlueprintPin*> Found;
	for (const FBlueprintPin& Pin : Pins)
	{
		if ((Pin.Type.Kind == EValueKind::Exec) == bExec)
		{
			Found.push_back(&Pin);
		}
	}
	return Found;
}

/** The place of a pin, the first one for an empty name; nothing if there is none. */
std::optional<size_t> FindPin(const std::vector<const FBlueprintPin*>& Pins, const std::string& Name)
{
	for (size_t Index = 0; Index < Pins.size(); ++Index)
	{
		if (Name.empty() || Pins[Index]->Name == Name)
		{
			return Index;
		}
	}
	return std::nullopt;
}

std::string JoinNames(const std::vector<const FBlueprintPin*>& Pins)
{
	std::string Names;
	for (const FBlueprintPin* const Pin : Pins)
	{
		Names += (Names.empty() ? "" : ", ") + Pin->Name;
	}
	return Names.empty() ? "none" : Names;
}
} // namespace

bool CanBlueprintsDeriveFrom(const UClass& Class)
{
	const bool bFits = Class.IsChildOf(AActor::StaticClass()) || Class.IsChildOf(UActorComponent::StaticClass()) ||
					   Class.IsChildOf(UGameInstance::StaticClass());
	return bFits && Class.CanBeDerivedFrom();
}

// ---- What others see of the class ----

FBlueprintClass::FBlueprintClass(
	FBlueprint InBlueprint, std::string Name, std::string File, const UClass& Parent, IAssetResolver* Assets)
	: Blueprint(std::move(InBlueprint)), ParentBlueprint(FindBlueprintOf(Parent))
{
	std::vector<FClassProperty> Properties;
	for (size_t Index = 0; Index < Blueprint.Variables.size(); ++Index)
	{
		const FBlueprintVariable& Variable = Blueprint.Variables[Index];
		FBlueprintValue& Value = Variables.emplace_back();
		if (const std::string Problem = ReadValues(Variable.Default, Variable.Type, Assets, Value); !Problem.empty())
		{
			Report(0, "The variable " + Variable.Name + " cannot begin as its Default: " + Problem);
		}
		if (Parent.FindProperty(Variable.Name) != nullptr)
		{
			Report(0, Blueprint.Parent + " has a property called " + Variable.Name + ": rename the variable");
		}
		FClassProperty& Property = Properties.emplace_back();
		Property.Name = Variable.Name;
		Property.Description = Variable.Description;
		Property.Type = Variable.Type;
		Property.Example = MakeDefaultValue(Variable.Type);
		Property.Flags =
			EClassPropertyFlags::Blueprint | EClassPropertyFlags::BlueprintRead | EClassPropertyFlags::BlueprintWrite;
		if (Variable.Type.bList)
		{
			Property.GetList = [this, Index](const UObject& Object)
			{ return FBlueprintInstance::Find(Object)->GetVariable(*this, Index).List; };
			Property.SetList =
				[this, Index](UObject& Object, const std::vector<FDynamicValue>& Values, const FPropertyContext&)
			{
				FBlueprintInstance::Find(Object)->GetVariable(*this, Index).List = Values;
				return true;
			};
			continue;
		}
		Property.Flags = Property.Flags | EClassPropertyFlags::Visible |
						 (Variable.bEditable ? EClassPropertyFlags::Edit : EClassPropertyFlags::None);
		Property.Get = [this, Index](const UObject& Object)
		{ return FBlueprintInstance::Find(Object)->GetVariable(*this, Index).Value; };
		Property.Set = [this, Index, Example = Property.Example](
						   UObject& Object, const FDynamicValue& NewValue, const FPropertyContext&)
		{
			const bool bFits = HasSameType(NewValue, Example);
			if (bFits)
			{
				FBlueprintInstance::Find(Object)->GetVariable(*this, Index).Value = NewValue;
			}
			return bFits;
		};
	}

	std::vector<FClassFunction> Functions;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		if (Node.Type != "CustomEvent")
		{
			continue;
		}
		const std::string EventName = Node.GetSetting("Name");
		std::string Problem = CheckBlueprintName(EventName);
		if (const FClassFunction* const Above = Parent.FindFunction(EventName);
			Above != nullptr && !Above->HasFlag(EClassFunctionFlags::Blueprint))
		{
			Problem = Blueprint.Parent + " has a function of that name";
		}
		else if (Blueprint.FindCustomEvent(EventName) != &Node && Problem.empty())
		{
			Problem = "there is another event of that name";
		}
		else if (FindBlueprintNodeType(EventName) != nullptr &&
				 FindBlueprintNodeType(EventName)->Use == EBlueprintNodeUse::Event)
		{
			Problem = "the engine has an event of that name";
		}
		if (!Problem.empty())
		{
			Report(Node.Id, "The event cannot be called \"" + EventName + "\": " + Problem);
			continue;
		}
		FClassFunction& Function = Functions.emplace_back();
		Function.Name = EventName;
		Function.Flags = EClassFunctionFlags::Callable | EClassFunctionFlags::Blueprint;
		for (const FBlueprintParameter& Parameter : Node.Parameters)
		{
			Function.Parameters.push_back({Parameter.Name, Parameter.Type, MakeDefaultValue(Parameter.Type)});
		}
		Function.Call = [EventName](UObject& Object, std::span<const FDynamicValue> Arguments, UWorld&, FDynamicValue*)
		{
			FBlueprintInstance::Find(Object)->CallEvent(EventName, Arguments);
			return true;
		};
	}
	Class = std::make_unique<UClass>(std::move(Name),
									 Blueprint.Description,
									 std::move(File),
									 Parent,
									 *this,
									 std::move(Properties),
									 std::move(Functions));

	for (const auto& [PropertyName, Json] : Blueprint.Defaults)
	{
		const FClassProperty* const Property = Parent.FindProperty(PropertyName);
		if (Property == nullptr || !Property->HasFlag(EClassPropertyFlags::Edit))
		{
			Report(0, Blueprint.Parent + " has no editable property called " + PropertyName + " for the Defaults");
			continue;
		}
		FDynamicValue Value = MakeDefaultValue(Property->Type);
		if (const std::string Problem = ReadValue(Json, Property->Type, Assets, Value); !Problem.empty())
		{
			Report(0, "The Defaults' " + PropertyName + " is not used: " + Problem);
			continue;
		}
		Defaults.emplace_back(Property, ToMemberValue(std::move(Value), Property->Example));
	}
	NumOwnProblems = Problems.size();
}

FBlueprintClass::~FBlueprintClass() = default;

int32 FBlueprintClass::FindVariable(std::string_view Name) const
{
	const FBlueprintVariable* const Variable = Blueprint.FindVariable(Name);
	return Variable != nullptr ? static_cast<int32>(Variable - Blueprint.Variables.data()) : -1;
}

const std::vector<size_t>& FBlueprintClass::FindEvent(std::string_view Name) const
{
	static const std::vector<size_t> Nothing;
	const auto Found = Events.find(Name);
	return Found != Events.end() ? Found->second : Nothing;
}

std::unique_ptr<IBlueprintInstance> FBlueprintClass::MakeInstance(UObject& Object) const
{
	return std::make_unique<FBlueprintInstance>(*this, Object);
}

void FBlueprintClass::ApplyDefaults(UObject& Object) const
{
	if (ParentBlueprint != nullptr)
	{
		ParentBlueprint->ApplyDefaults(Object);
	}
	for (const auto& [Property, Value] : Defaults)
	{
		Property->Set(Object, Value, FPropertyContext{nullptr, KnownClasses});
	}
}

// ---- The graph ----

void FBlueprintClass::Compile(const FBlueprintContext& Context)
{
	Problems.resize(NumOwnProblems);
	KnownClasses = Context.Classes;
	Nodes.clear();
	Outputs.clear();
	Events.clear();
	InputNodes.clear();

	std::vector<FBlueprintPins> Pins;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		const FBlueprintPins& Own = Pins.emplace_back(GetBlueprintPins(Blueprint, Node, Context));
		FCompiledNode& Compiled = Nodes.emplace_back();
		Compiled.Type = FindBlueprintNodeType(Node.Type);
		Compiled.Id = Node.Id;
		Compiled.Title = GetBlueprintNodeTitle(Node);
		Compiled.bPure = GetPins(Own.Inputs, true).empty() && Compiled.Type != nullptr &&
						 Compiled.Type->Use != EBlueprintNodeUse::Event;
		Compiled.FirstOutput = Outputs.size();
		for (const FBlueprintPin* const Output : GetPins(Own.Outputs, false))
		{
			Outputs.push_back({MakeDefaultValue(Output->Type), {}});
		}
		Compiled.NumOutputs = Outputs.size() - Compiled.FirstOutput;
		if (!Own.Problem.empty())
		{
			Report(Node.Id, Own.Problem);
			Compiled.bBroken = true;
		}
	}
	for (size_t Index = 0; Index < Nodes.size(); ++Index)
	{
		if (!Nodes[Index].bBroken)
		{
			CompileNode(Index, Pins, Context);
		}
	}
	FindCircles();
}

void FBlueprintClass::CompileNode(size_t Index,
								  const std::vector<FBlueprintPins>& Pins,
								  const FBlueprintContext& Context)
{
	const FBlueprintNode& Node = Blueprint.Nodes[Index];
	FCompiledNode& Compiled = Nodes[Index];
	const auto Fail = [this, &Node, &Compiled](std::string Message)
	{
		Report(Node.Id, std::move(Message));
		Compiled.bBroken = true;
	};
	const auto FindNodeIndex = [this](uint32 Id) -> int32
	{
		const FBlueprintNode* const Found = Blueprint.FindNode(Id);
		return Found != nullptr ? static_cast<int32>(Found - Blueprint.Nodes.data()) : -1;
	};

	const std::vector<const FBlueprintPin*> Inputs = GetPins(Pins[Index].Inputs, false);
	for (const FBlueprintPin* const Pin : Inputs)
	{
		FCompiledInput& Input = Compiled.Inputs.emplace_back();
		Input.Type = Pin->Type;
		Input.bSelf = Pin->bSelf;
		Input.Constant.Value = Pin->Default;
		if (const auto Link = Node.Inputs.find(Pin->Name); Link != Node.Inputs.end())
		{
			const int32 From = FindNodeIndex(Link->second.Node);
			if (From < 0)
			{
				Fail(Pin->Name + " comes from node " + std::to_string(Link->second.Node) + ", which is not there");
				continue;
			}
			const auto Source = static_cast<size_t>(From);
			if (!Pins[Source].Problem.empty())
			{
				// It gives nothing, and what is wrong with it is said already.
				Compiled.bBroken = true;
				continue;
			}
			const std::vector<const FBlueprintPin*> Given = GetPins(Pins[Source].Outputs, false);
			const std::optional<size_t> Place = FindPin(Given, Link->second.Pin);
			if (!Place)
			{
				Fail(Pin->Name + " comes from an output called \"" + Link->second.Pin + "\" that " +
					 Nodes[Source].Title + " does not have. It has " + JoinNames(Given));
				continue;
			}
			Input.From = Given[*Place]->Type;
			if (!CanConvertValue(Input.From, Input.Type))
			{
				Fail(Pin->Name + " must be a " + LexToString(Input.Type) + ", and what comes in is a " +
					 LexToString(Input.From));
				continue;
			}
			Input.Node = From;
			Input.Output = Nodes[Source].FirstOutput + *Place;
		}
		else if (const auto Value = Node.Values.find(Pin->Name); Value != Node.Values.end())
		{
			std::string Problem = ReadValues(Value->second, Pin->Type, Context.Assets, Input.Constant);
			if (Problem.empty() && Pin->Type.Kind == EValueKind::Class)
			{
				const std::string& Name = std::get<std::string>(Input.Constant.Value);
				const bool bThere = Name.empty() || Name == Context.ClassName || Context.Classes == nullptr ||
									Context.Classes->Find(Name) != nullptr;
				Problem = bThere ? std::string() : "there is no class called " + Name;
			}
			if (!Problem.empty())
			{
				Fail(Pin->Name + " is not usable: " + Problem);
			}
		}
	}
	const auto CheckNames = [&](const auto& Named, const char* What)
	{
		for (const auto& [Name, Value] : Named)
		{
			if (!FindPin(Inputs, Name) || Name.empty())
			{
				Fail(std::string(What) + " an input called \"" + Name + "\" that there is none of. There are " +
					 JoinNames(Inputs));
			}
		}
	};
	CheckNames(Node.Inputs, "Inputs has");
	CheckNames(Node.Values, "Values has");

	const std::vector<const FBlueprintPin*> Exits = GetPins(Pins[Index].Outputs, true);
	Compiled.Exits.resize(Exits.size());
	// What is wrong with a way out does not keep the node from running, up to there.
	for (const auto& [Name, Link] : Node.Then)
	{
		const std::optional<size_t> Exit = Name.empty() ? std::nullopt : FindPin(Exits, Name);
		const int32 To = FindNodeIndex(Link.Node);
		if (!Exit || To < 0)
		{
			Report(Node.Id,
				   !Exit ? "Then has a way out called \"" + Name + "\" that there is none of. There are " +
							   JoinNames(Exits)
						 : Name + " leads to node " + std::to_string(Link.Node) + ", which is not there");
			continue;
		}
		if (!Pins[static_cast<size_t>(To)].Problem.empty())
		{
			continue;
		}
		const std::vector<const FBlueprintPin*> Entries = GetPins(Pins[static_cast<size_t>(To)].Inputs, true);
		const std::optional<size_t> Entry = FindPin(Entries, Link.Pin);
		if (!Entry)
		{
			Report(Node.Id,
				   Name + " leads to " + Nodes[static_cast<size_t>(To)].Title +
					   (Entries.empty()
							? ", which cannot be entered: it runs when its outputs are asked for"
							: ", which has no way in called \"" + Link.Pin + "\". It has " + JoinNames(Entries)));
			continue;
		}
		Compiled.Exits[*Exit] = {To, *Entry};
	}

	for (const FBlueprintSettingType& Setting : Compiled.Type->Settings)
	{
		Compiled.Settings.push_back(GetBlueprintSetting(Node, Setting.Name));
	}
	FindWhatNodeNames(Compiled, Context);
	if (Compiled.Type->Use == EBlueprintNodeUse::Event && !Compiled.bBroken)
	{
		if (Compiled.Type->bEachFrame)
		{
			InputNodes.push_back(Index);
		}
		else
		{
			Events[GetEventName(Node)].push_back(Index);
		}
	}
}

void FBlueprintClass::FindWhatNodeNames(FCompiledNode& Node, const FBlueprintContext& Context)
{
	const auto Find = [&Node](EBlueprintSetting Type) -> const std::string*
	{
		for (size_t Index = 0; Index < Node.Settings.size(); ++Index)
		{
			if (Node.Type->Settings[Index].Type == Type)
			{
				return &Node.Settings[Index];
			}
		}
		return nullptr;
	};
	// All of it is there, or the node's pins would have a problem already.
	const std::string* const ClassName = Find(EBlueprintSetting::Class);
	const bool bOwnClass = ClassName == nullptr || ClassName->empty() || *ClassName == Context.ClassName;
	Node.Class = bOwnClass || Context.Classes == nullptr ? Class.get() : Context.Classes->Find(*ClassName);
	for (const EBlueprintSetting Type : {EBlueprintSetting::Variable, EBlueprintSetting::ListVariable})
	{
		if (const std::string* const Name = Find(Type); Name != nullptr && Node.Class != nullptr)
		{
			Node.Property = Node.Class->FindProperty(*Name);
		}
	}
	if (const std::string* const Name = Find(EBlueprintSetting::Function); Name != nullptr && Node.Class != nullptr)
	{
		Node.Function = Node.Class->FindFunction(*Name);
	}
	if (const std::string* const Name = Find(EBlueprintSetting::Component); Name != nullptr && Context.Types != nullptr)
	{
		Node.Component = Context.Types->FindComponentType(*Name);
		if (const std::string* const PropertyName = Find(EBlueprintSetting::ComponentProperty);
			PropertyName != nullptr && Node.Component != nullptr)
		{
			Node.ComponentProperty = Node.Component->FindProperty(*PropertyName);
		}
	}
}

void FBlueprintClass::FindCircles()
{
	// What a pure node gives needs what it is given first. 0: not looked at yet, 1: being looked at, 2: done.
	std::vector<uint8> Marks(Nodes.size(), 0);
	const auto Visit = [this, &Marks](const auto& Self, size_t Index) -> bool
	{
		if (!Nodes[Index].bPure || Marks[Index] == 2)
		{
			return true;
		}
		if (Marks[Index] == 1)
		{
			return false;
		}
		Marks[Index] = 1;
		for (const FCompiledInput& Input : Nodes[Index].Inputs)
		{
			if (Input.IsConnected() && !Nodes[Index].bBroken && !Self(Self, static_cast<size_t>(Input.Node)))
			{
				Report(Nodes[Index].Id, "What it is given depends on what it gives");
				Nodes[Index].bBroken = true;
			}
		}
		Marks[Index] = 2;
		return true;
	};
	for (size_t Index = 0; Index < Nodes.size(); ++Index)
	{
		Visit(Visit, Index);
	}
}

std::vector<FBlueprintProblem> CheckBlueprint(const FBlueprint& Blueprint, const FBlueprintContext& Context)
{
	PP_CHECKF(Context.Classes != nullptr, "A Blueprint is checked with the classes there are");
	const UClass* const Parent = Context.Classes->Find(Blueprint.Parent);
	std::string Problem = CheckParent(Parent, Blueprint.Parent);
	if (Problem.empty() && !Context.ClassName.empty())
	{
		for (const UClass* Each = Parent; Each != nullptr; Each = Each->GetSuperClass())
		{
			Problem = Each->GetName() == Context.ClassName ? "it cannot derive from itself" : Problem;
		}
	}
	if (!Problem.empty())
	{
		return {{0, Problem}};
	}
	FBlueprintClass Class(
		Blueprint, Context.ClassName.empty() ? "Blueprint" : Context.ClassName, {}, *Parent, Context.Assets);
	Class.Compile(Context);
	return Class.GetProblems();
}

// ---- The Blueprints of a project ----

void FBlueprintLibrary::Load(const std::filesystem::path& Root,
							 FClassRegistry& Classes,
							 const FTypeRegistry* Types,
							 IAssetResolver* Assets)
{
	PP_CHECKF(Files.empty(), "The Blueprints are loaded already");
	std::vector<std::optional<FBlueprint>> Documents;
	for (std::string& Reference : ListProjectFiles(Root, {BlueprintFileSuffix}))
	{
		FFile& File = Files.emplace_back();
		const std::filesystem::path Path = Root / PathFromUtf8(Reference);
		File.Reference = std::move(Reference);
		File.ClassName = GetBlueprintClassName(Path);
		std::vector<std::string> Warnings;
		std::string Error = CheckBlueprintName(File.ClassName);
		if (Error.empty() && Classes.Find(File.ClassName) != nullptr)
		{
			Error = "the game has a class called " + File.ClassName + " already: rename the file";
		}
		const bool bTwice = std::any_of(Files.begin(),
										std::prev(Files.end()),
										[&File](const FFile& Other) { return Other.ClassName == File.ClassName; });
		if (Error.empty() && bTwice)
		{
			Error = "another Blueprint is called " + File.ClassName + " too: rename one of the files";
		}
		Documents.push_back(Error.empty() ? LoadBlueprint(Path, Warnings, Error) : std::nullopt);
		for (std::string& Warning : Warnings)
		{
			File.Problems.push_back({0, std::move(Warning)});
		}
		if (!Error.empty())
		{
			File.Problems.push_back({0, std::move(Error)});
		}
	}
	// Those that derive from others come after them.
	for (bool bAdded = true; bAdded;)
	{
		bAdded = false;
		for (size_t Index = 0; Index < Files.size(); ++Index)
		{
			FFile& File = Files[Index];
			const UClass* const Parent = Documents[Index] ? Classes.Find(Documents[Index]->Parent) : nullptr;
			if (Parent == nullptr || !CheckParent(Parent, {}).empty())
			{
				continue;
			}
			File.Class = std::make_unique<FBlueprintClass>(
				std::move(*Documents[Index]), File.ClassName, File.Reference, *Parent, Assets);
			Documents[Index].reset();
			Classes.Add(&File.Class->GetClass());
			bAdded = true;
		}
	}
	for (size_t Index = 0; Index < Files.size(); ++Index)
	{
		FFile& File = Files[Index];
		if (File.Class != nullptr)
		{
			File.Class->Compile({&Classes, Types, Assets, File.ClassName});
			const std::vector<FBlueprintProblem>& Problems = File.Class->GetProblems();
			File.Problems.insert(File.Problems.end(), Problems.begin(), Problems.end());
		}
		else if (Documents[Index])
		{
			const std::string& Parent = Documents[Index]->Parent;
			File.Problems.push_back({0, CheckParent(Classes.Find(Parent), Parent)});
		}
		for (const FBlueprintProblem& Problem : File.Problems)
		{
			PP_LOG(Gameplay,
				   Error,
				   "%s%s: %s",
				   File.Reference.c_str(),
				   Problem.Node != 0 ? (", node " + std::to_string(Problem.Node)).c_str() : "",
				   Problem.Message.c_str());
		}
	}
}

void FBlueprintLibrary::Unload(FClassRegistry& Classes)
{
	for (const FFile& File : Files)
	{
		if (File.Class != nullptr)
		{
			Classes.Remove(&File.Class->GetClass());
		}
	}
	Files.clear();
}

const FBlueprintLibrary::FFile* FBlueprintLibrary::FindFile(std::string_view ClassName) const
{
	const auto Found =
		std::find_if(Files.begin(),
					 Files.end(),
					 [ClassName](const FFile& File) { return File.ClassName == ClassName && File.Class != nullptr; });
	return Found != Files.end() ? &*Found : nullptr;
}
