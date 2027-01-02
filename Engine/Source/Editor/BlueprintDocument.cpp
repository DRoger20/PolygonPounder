#include "Editor/BlueprintDocument.h"

#include "Core/Project.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/PlayerInput.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>
#include <utility>

namespace
{
using EKind = EValueKind;

/** The pins of all nodes of a graph, by their ids. */
using FPinTable = std::map<uint32, FBlueprintPins>;

FPinTable MakePinTable(const FBlueprint& Blueprint, const FBlueprintContext& Context)
{
	FPinTable Table;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		Table.emplace(Node.Id, GetBlueprintPins(Blueprint, Node, Context));
	}
	return Table;
}

bool IsExec(const FBlueprintPin& Pin)
{
	return Pin.Type.Kind == EKind::Exec;
}

/** The pin that one end of a link names, where an empty name is the first that fits; null if there is none. */
const FBlueprintPin* FindLinked(const std::vector<FBlueprintPin>& Pins, std::string_view Name, bool bExec)
{
	const auto Found = std::find_if(Pins.begin(),
									Pins.end(),
									[Name, bExec](const FBlueprintPin& Pin)
									{ return IsExec(Pin) == bExec && (Name.empty() || Pin.Name == Name); });
	return Found != Pins.end() ? &*Found : nullptr;
}

/** How a link names a pin: not at all if it is the first that fits. */
std::string MakeLinkName(const std::vector<FBlueprintPin>& Pins, const FBlueprintPin& Pin)
{
	return FindLinked(Pins, {}, IsExec(Pin)) == &Pin ? std::string() : Pin.Name;
}

/** The name of the pin that a link leads to, which the canvas has to know in full. */
std::string GetLinkedName(const FPinTable& Table, const FBlueprintLink& Link, bool bExec)
{
	const auto Node = Table.find(Link.Node);
	if (Node == Table.end())
	{
		return Link.Pin;
	}
	const FBlueprintPin* const Pin = FindLinked(bExec ? Node->second.Inputs : Node->second.Outputs, Link.Pin, bExec);
	return Pin != nullptr ? Pin->Name : Link.Pin;
}

ImU32 GetNodeColor(const FBlueprintNodeType* Type)
{
	constexpr ImU32 EventColor = IM_COL32(146, 32, 28, 255);
	constexpr ImU32 ActionColor = IM_COL32(38, 84, 128, 255);
	constexpr ImU32 FlowColor = IM_COL32(88, 88, 92, 255);
	constexpr ImU32 PureColor = IM_COL32(56, 104, 58, 255);
	constexpr ImU32 UnknownColor = IM_COL32(120, 20, 90, 255);
	if (Type == nullptr)
	{
		return UnknownColor;
	}
	switch (Type->Use)
	{
		case EBlueprintNodeUse::Event:
			return EventColor;
		case EBlueprintNodeUse::Action:
			return ActionColor;
		case EBlueprintNodeUse::Flow:
			return std::string_view(Type->Name) == "Call" ? ActionColor : FlowColor;
		case EBlueprintNodeUse::Pure:
			break;
	}
	return PureColor;
}

/** What a value is as text, as it is where nothing else is said. */
std::string FormatDefault(const FBlueprintPin& Pin)
{
	if (Pin.bSelf)
	{
		return "self";
	}
	if (Pin.Type.Kind == EKind::Actor || Pin.Type.Kind == EKind::Asset)
	{
		return "None";
	}
	return std::get<std::string>(ConvertValue(Pin.Default, Pin.Type, EKind::String));
}

FGraphPin MakePin(const FBlueprintPin& Pin, const FBlueprintNode& Node, bool bOutput)
{
	FGraphPin Result;
	Result.Name = Pin.Name;
	Result.Color = GetBlueprintTypeColor(Pin.Type);
	if (IsExec(Pin))
	{
		Result.Shape = EGraphPinShape::Arrow;
		const bool bOnly = Pin.Name == BlueprintEntryName || Pin.Name == BlueprintExitName;
		Result.Label = bOnly ? std::string() : Pin.Name;
		Result.Tooltip = bOutput ? "What is next" : "Runs the node";
		return Result;
	}
	Result.Label = Pin.Name;
	Result.Tooltip = LexToString(Pin.Type) + (Pin.Tooltip.empty() ? "" : ": " + Pin.Tooltip);
	if (!bOutput)
	{
		const auto Value = Node.Values.find(Pin.Name);
		Result.Value = Value != Node.Values.end() ? FormatBlueprintValue(Value->second) : FormatDefault(Pin);
	}
	return Result;
}

/** What the settings of a node say that its title does not. */
std::string MakeSubtitle(const FBlueprintNode& Node, const FBlueprintNodeType& Type)
{
	std::string Subtitle;
	for (const FBlueprintSettingType& Setting : Type.Settings)
	{
		const std::string Value = GetBlueprintSetting(Node, Setting.Name);
		const std::string InTitle = "{" + std::string(Setting.Name) + "}";
		if (!Value.empty() && Value != Setting.Default &&
			std::string_view(Type.Title).find(InTitle) == std::string::npos)
		{
			Subtitle += (Subtitle.empty() ? "" : "  ") + Value;
		}
	}
	return Subtitle;
}

FBlueprintNode MakeNode(std::string Type, std::map<std::string, std::string> Settings = {})
{
	FBlueprintNode Node;
	Node.Type = std::move(Type);
	Node.Settings = std::move(Settings);
	return Node;
}

const UClass* FindClass(const FBlueprintContext& Context, std::string_view Name)
{
	return Context.Classes != nullptr ? Context.Classes->Find(Name) : nullptr;
}

/** What a class has itself, of what it has with all that is above it. */
template <typename T>
std::vector<const T*> RemoveInherited(std::vector<const T*> All, const std::vector<const T*>& Inherited)
{
	std::erase_if(All,
				  [&Inherited](const T* Each)
				  { return std::find(Inherited.begin(), Inherited.end(), Each) != Inherited.end(); });
	return All;
}

/** Whether a line can lead from one pin to another. */
std::string CheckPins(const FBlueprintPin& Output, const FBlueprintPin& Input)
{
	if (IsExec(Output) != IsExec(Input))
	{
		return "White arrows say what is next, and only lead to each other";
	}
	if (!IsExec(Output) && !CanConvertValue(Output.Type, Input.Type))
	{
		return LexToString(Output.Type) + " cannot be used as " + LexToString(Input.Type);
	}
	return {};
}

/** The first pin of a new node that a line from another pin can go to, or null. */
const FBlueprintPin* FindFitting(const FBlueprintPins& Pins, const FBlueprintPin& From, bool bFromOutput)
{
	const std::vector<FBlueprintPin>& Candidates = bFromOutput ? Pins.Inputs : Pins.Outputs;
	// One of the same type before one that only can be made of it.
	const auto Same = std::find_if(
		Candidates.begin(), Candidates.end(), [&From](const FBlueprintPin& Pin) { return Pin.Type == From.Type; });
	if (Same != Candidates.end())
	{
		return &*Same;
	}
	const auto Found = std::find_if(Candidates.begin(),
									Candidates.end(),
									[&From, bFromOutput](const FBlueprintPin& Pin)
									{ return (bFromOutput ? CheckPins(From, Pin) : CheckPins(Pin, From)).empty(); });
	return Found != Candidates.end() ? &*Found : nullptr;
}

const FBlueprintPin* FindPin(const FBlueprintPins& Pins, const FGraphPinRef& Pin)
{
	return Pin.bOutput ? Pins.FindOutput(Pin.Pin) : Pins.FindInput(Pin.Pin);
}

/** Whether a node is given something by another one without running before it, directly or through others. */
bool DependsOn(const FBlueprint& Blueprint, const FPinTable& Table, uint32 Id, uint32 Other, std::set<uint32>& Seen)
{
	const auto Pins = Table.find(Id);
	const FBlueprintNode* const Node = Blueprint.FindNode(Id);
	if (Node == nullptr || Pins == Table.end() || !Seen.insert(Id).second)
	{
		return false;
	}
	const bool bPure = std::none_of(Pins->second.Inputs.begin(), Pins->second.Inputs.end(), IsExec) &&
					   std::none_of(Pins->second.Outputs.begin(), Pins->second.Outputs.end(), IsExec);
	if (!bPure)
	{
		return false;
	}
	return Id == Other ||
		   std::any_of(Node->Inputs.begin(),
					   Node->Inputs.end(),
					   [&](const auto& Input) { return DependsOn(Blueprint, Table, Input.second.Node, Other, Seen); });
}

void AddUnique(std::vector<std::string>& Names, const std::string& Name)
{
	if (std::find(Names.begin(), Names.end(), Name) == Names.end())
	{
		Names.push_back(Name);
	}
}

std::vector<std::string> SplitChoices(std::string_view Choices)
{
	std::vector<std::string> Names;
	while (!Choices.empty())
	{
		const size_t End = std::min(Choices.find(','), Choices.size());
		Names.emplace_back(Choices.substr(0, End));
		Choices.remove_prefix(std::min(End + 1, Choices.size()));
	}
	return Names;
}

/** The variables that nodes can name, of a class or, without one, of the Blueprint and all it derives from. */
std::vector<std::string> ListVariables(const FBlueprint& Blueprint,
									   const FBlueprintContext& Context,
									   const std::string& ClassName,
									   bool bLists,
									   bool bToSet)
{
	std::vector<std::string> Names;
	const bool bOwn = ClassName.empty() || ClassName == Context.ClassName;
	if (bOwn)
	{
		for (const FBlueprintVariable& Variable : Blueprint.Variables)
		{
			if (Variable.Type.bList == bLists)
			{
				Names.push_back(Variable.Name);
			}
		}
	}
	if (const UClass* const Class = FindClass(Context, bOwn ? Blueprint.Parent : ClassName))
	{
		for (const FClassProperty* const Property : Class->GetProperties())
		{
			if (Property->CanBlueprintsRead() && Property->Type.bList == bLists &&
				(!bToSet || Property->CanBlueprintsWrite()))
			{
				AddUnique(Names, Property->Name);
			}
		}
	}
	return Names;
}

/** The events that what a Blueprint derives from can have: C++ declares them, or a parent Blueprint has them. */
std::vector<const FClassFunction*>
ListEvents(const FBlueprint& Blueprint, const FBlueprintContext& Context, EClassFunctionFlags Flag)
{
	const UClass* const Parent = FindClass(Context, Blueprint.Parent);
	std::vector<const FClassFunction*> Events = Parent != nullptr ? Parent->GetFunctions() : decltype(Events)();
	std::erase_if(Events, [Flag](const FClassFunction* Function) { return !Function->HasFlag(Flag); });
	return Events;
}

/** Collects what MakeBlueprintMenu gives. */
class FMenuMaker
{
public:
	FMenuMaker(const FBlueprint& InBlueprint, const FBlueprintContext& InContext)
		: Blueprint(InBlueprint), Context(InContext)
	{
	}

	std::vector<FBlueprintMenuEntry> Make()
	{
		AddOwn();
		AddKinds();
		AddEvents();
		if (Context.Classes != nullptr)
		{
			const UClass* const Parent = Context.Classes->Find(Blueprint.Parent);
			for (const UClass* const Class : Context.Classes->GetClasses())
			{
				if (Class->GetName() != Context.ClassName)
				{
					AddClass(*Class, Parent != nullptr && Parent->IsChildOf(Class));
				}
			}
		}
		return std::move(Entries);
	}

private:
	void Add(FBlueprintNode Node, std::string Category, const std::string& Tooltip, const std::string& Keywords = {})
	{
		FGraphMenuItem Item{std::move(Category), GetBlueprintNodeTitle(Node), Tooltip, Node.Type + " " + Keywords};
		Entries.push_back({std::move(Item), std::move(Node)});
	}

	/** What the Blueprint has itself. */
	void AddOwn()
	{
		constexpr const char* Category = "This Blueprint";
		for (const FBlueprintVariable& Variable : Blueprint.Variables)
		{
			AddVariable(Variable.Name, {}, Variable.Type, true, Variable.Description, Category);
		}
		for (const FBlueprintNode& Node : Blueprint.Nodes)
		{
			if (Node.Type == "CustomEvent")
			{
				Add(MakeNode("Call", {{"Function", Node.GetSetting("Name")}}), Category, "Runs this event");
			}
		}
	}

	void AddVariable(const std::string& Name,
					 const std::string& Class,
					 const FValueType& Type,
					 bool bCanSet,
					 const std::string& Description,
					 const std::string& Category)
	{
		std::map<std::string, std::string> Settings{{"Variable", Name}};
		if (!Type.bList)
		{
			if (!Class.empty())
			{
				Settings.emplace("Class", Class);
			}
			Add(MakeNode("GetVariable", Settings), Category, Description);
			if (bCanSet)
			{
				Add(MakeNode("SetVariable", Settings), Category, Description);
			}
			return;
		}
		for (const FBlueprintNodeType& Kind : GetBlueprintNodeTypes())
		{
			// The nodes for lists work with those of the Blueprint itself.
			if (Class.empty() && IsForLists(Kind) && (bCanSet || Kind.Use != EBlueprintNodeUse::Action))
			{
				Add(MakeNode(Kind.Name, Settings), Category, Kind.Tooltip);
			}
		}
	}

	static bool IsForLists(const FBlueprintNodeType& Kind)
	{
		return std::any_of(Kind.Settings.begin(),
						   Kind.Settings.end(),
						   [](const FBlueprintSettingType& Setting)
						   { return Setting.Type == EBlueprintSetting::ListVariable; });
	}

	/** Every kind of node, but for those that are there with what they can name. */
	void AddKinds()
	{
		for (const FBlueprintNodeType& Kind : GetBlueprintNodeTypes())
		{
			const std::string_view Name = Kind.Name;
			if (Name == "GetVariable" || Name == "SetVariable" || Name == "Call" || Name == "NativeEvent" ||
				Name == "CallParent" || IsForLists(Kind))
			{
				continue;
			}
			FBlueprintNode Node = MakeNode(Kind.Name);
			// Whoever looks for "Cast to" wants to read that, and not what is missing yet.
			std::string Title = Kind.Title;
			std::erase_if(Title, [](char Letter) { return Letter == '{' || Letter == '}'; });
			FGraphMenuItem Item{Kind.Category, std::move(Title), Kind.Tooltip, Kind.Name};
			Entries.push_back({std::move(Item), std::move(Node)});
		}
	}

	/** The events that C++ leaves to Blueprints, and those of a parent that is a Blueprint. */
	void AddEvents()
	{
		for (const FClassFunction* const Event : ListEvents(Blueprint, Context, EClassFunctionFlags::Event))
		{
			Add(MakeNode("NativeEvent", {{"Name", Event->Name}}), "Events", Event->Description);
		}
		const UClass* const Parent = FindClass(Context, Blueprint.Parent);
		if (Parent == nullptr || Parent->GetBlueprint() == nullptr)
		{
			return;
		}
		std::set<std::string> Names;
		for (const FBlueprintNode& Node : Blueprint.Nodes)
		{
			const bool bNamed = Node.Type == "CustomEvent" || Node.Type == "NativeEvent";
			const std::string Name = bNamed ? Node.GetSetting("Name") : Node.Type;
			if (FindParentEvent(Blueprint, Name, Context) && Names.insert(Name).second)
			{
				Add(MakeNode("CallParent", {{"Event", Name}}),
					"Events",
					"Runs what " + Blueprint.Parent + " does at this event, in whose place this Blueprint's own is");
			}
		}
	}

	/** What a class has of its own, as those above it are in the menu too. */
	void AddClass(const UClass& Class, bool bOwn)
	{
		const UClass* const Super = Class.GetSuperClass();
		const std::string Name = bOwn ? std::string() : Class.GetName();
		for (const FClassFunction* const Function : RemoveInherited(
				 Class.GetFunctions(), Super != nullptr ? Super->GetFunctions() : decltype(Class.GetFunctions())()))
		{
			if (!Function->HasFlag(EClassFunctionFlags::Callable))
			{
				continue;
			}
			// Those of an actor are also for other ones, which a Target says.
			std::map<std::string, std::string> Settings{{"Function", Function->Name}};
			if (!Function->HasFlag(EClassFunctionFlags::Blueprint) || !bOwn)
			{
				Settings.emplace("Class", Class.GetName());
			}
			Add(MakeNode("Call", std::move(Settings)),
				"Class " + Class.GetName(),
				Function->Description,
				Function->Name);
		}
		for (const FClassProperty* const Property : RemoveInherited(
				 Class.GetProperties(), Super != nullptr ? Super->GetProperties() : decltype(Class.GetProperties())()))
		{
			if (Property->CanBlueprintsRead())
			{
				AddVariable(Property->Name,
							Name,
							Property->Type,
							Property->CanBlueprintsWrite(),
							Property->Description,
							"Class " + Class.GetName());
			}
		}
	}

	const FBlueprint& Blueprint;
	const FBlueprintContext& Context;
	std::vector<FBlueprintMenuEntry> Entries;
};
} // namespace

FBlueprint MakeNewBlueprint()
{
	FBlueprint Blueprint;
	FBlueprintNode Begin = MakeNode("BeginPlay");
	Begin.Id = 1;
	FBlueprintNode Tick = MakeNode("Tick");
	Tick.Id = 2;
	Tick.Position = glm::vec2(0.0f, 160.0f);
	Blueprint.Nodes = {std::move(Begin), std::move(Tick)};
	return Blueprint;
}

ImU32 GetBlueprintTypeColor(const FValueType& Type)
{
	switch (Type.Kind)
	{
		case EKind::Exec:
			return IM_COL32(235, 235, 235, 255);
		case EKind::Bool:
			return IM_COL32(200, 50, 45, 255);
		case EKind::Int:
			return IM_COL32(40, 210, 165, 255);
		case EKind::Float:
			return IM_COL32(150, 225, 75, 255);
		case EKind::Vector2D:
			return IM_COL32(205, 180, 85, 255);
		case EKind::Vector:
			return IM_COL32(245, 200, 45, 255);
		case EKind::Rotator:
			return IM_COL32(155, 170, 245, 255);
		case EKind::Color:
			return IM_COL32(245, 140, 60, 255);
		case EKind::String:
			return IM_COL32(235, 75, 195, 255);
		case EKind::Actor:
			return IM_COL32(60, 155, 235, 255);
		case EKind::Class:
			return IM_COL32(145, 85, 225, 255);
		case EKind::Asset:
			break;
	}
	return IM_COL32(45, 165, 165, 255);
}

std::string FormatBlueprintValue(const FJson& Value)
{
	if (Value.is_string())
	{
		return Value.get<std::string>();
	}
	if (Value.is_number_float())
	{
		char Buffer[32];
		std::snprintf(Buffer, sizeof(Buffer), "%.4g", static_cast<double>(Value.get<float>()));
		return Buffer;
	}
	if (Value.is_array())
	{
		std::string Text;
		for (const FJson& Entry : Value)
		{
			Text += (Text.empty() ? "" : ", ") + FormatBlueprintValue(Entry);
		}
		return Text;
	}
	return Value.is_null() ? std::string() : WriteJson(Value, /*bPretty*/ false);
}

FGraphContent MakeBlueprintContent(const FBlueprint& Blueprint,
								   const FBlueprintContext& Context,
								   std::span<const FBlueprintProblem> Problems)
{
	const FPinTable Table = MakePinTable(Blueprint, Context);
	FGraphContent Content;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
		FGraphNode& Result = Content.Nodes.emplace_back();
		Result.Id = Node.Id;
		Result.Title = GetBlueprintNodeTitle(Node);
		Result.Color = GetNodeColor(Type);
		Result.Position = Node.Position;
		if (Type != nullptr)
		{
			Result.Tooltip = Type->Tooltip;
			Result.Subtitle = MakeSubtitle(Node, *Type);
		}
		const FBlueprintPins& Pins = Table.at(Node.Id);
		for (const FBlueprintPin& Pin : Pins.Inputs)
		{
			Result.Inputs.push_back(MakePin(Pin, Node, false));
		}
		for (const FBlueprintPin& Pin : Pins.Outputs)
		{
			Result.Outputs.push_back(MakePin(Pin, Node, true));
		}
		for (const FBlueprintProblem& Problem : Problems)
		{
			if (Problem.Node == Node.Id)
			{
				Result.Problem += (Result.Problem.empty() ? "" : "\n") + Problem.Message;
			}
		}
		for (const auto& [Name, Link] : Node.Inputs)
		{
			Content.Links.push_back({Link.Node, GetLinkedName(Table, Link, false), Node.Id, Name});
		}
		for (const auto& [Name, Link] : Node.Then)
		{
			Content.Links.push_back({Node.Id, Name, Link.Node, GetLinkedName(Table, Link, true)});
		}
	}
	return Content;
}

void ArrangeBlueprint(FBlueprint& Blueprint, const FBlueprintContext& Context)
{
	const bool bOnTopOfEachOther =
		Blueprint.Nodes.size() > 1 && std::all_of(Blueprint.Nodes.begin(),
												  Blueprint.Nodes.end(),
												  [&Blueprint](const FBlueprintNode& Node)
												  { return Node.Position == Blueprint.Nodes.front().Position; });
	if (!bOnTopOfEachOther)
	{
		return;
	}
	for (const auto& [Id, Place] : ArrangeGraph(MakeBlueprintContent(Blueprint, Context, {})))
	{
		Blueprint.FindNode(Id)->Position = Place;
	}
}

std::string ConnectBlueprintPins(FBlueprint& Blueprint, const FBlueprintContext& Context, const FGraphLink& Link)
{
	const FPinTable Table = MakePinTable(Blueprint, Context);
	const auto From = Table.find(Link.From);
	const auto To = Table.find(Link.To);
	const FBlueprintPin* const Output = From != Table.end() ? From->second.FindOutput(Link.Output) : nullptr;
	const FBlueprintPin* const Input = To != Table.end() ? To->second.FindInput(Link.Input) : nullptr;
	if (Output == nullptr || Input == nullptr)
	{
		return "There is no such pin";
	}
	if (std::string Problem = CheckPins(*Output, *Input); !Problem.empty())
	{
		return Problem;
	}
	if (IsExec(*Output))
	{
		Blueprint.FindNode(Link.From)->Then[Link.Output] = {Link.To, MakeLinkName(To->second.Inputs, *Input)};
		return {};
	}
	std::set<uint32> Seen;
	if (DependsOn(Blueprint, Table, Link.From, Link.To, Seen))
	{
		return "It would depend on what it gives itself";
	}
	Blueprint.FindNode(Link.To)->Inputs[Link.Input] = {Link.From, MakeLinkName(From->second.Outputs, *Output)};
	return {};
}

void BreakBlueprintPin(FBlueprint& Blueprint, const FBlueprintContext& Context, const FGraphPinRef& Pin)
{
	const FPinTable Table = MakePinTable(Blueprint, Context);
	for (FBlueprintNode& Node : Blueprint.Nodes)
	{
		const bool bOwn = Node.Id == Pin.Node;
		std::erase_if(Node.Inputs,
					  [&](const auto& Input)
					  {
						  return Pin.bOutput ? Input.second.Node == Pin.Node &&
												   GetLinkedName(Table, Input.second, false) == Pin.Pin
											 : bOwn && Input.first == Pin.Pin;
					  });
		std::erase_if(Node.Then,
					  [&](const auto& Exit)
					  {
						  return Pin.bOutput ? bOwn && Exit.first == Pin.Pin
											 : Exit.second.Node == Pin.Node &&
												   GetLinkedName(Table, Exit.second, true) == Pin.Pin;
					  });
	}
}

void RemoveBlueprintNode(FBlueprint& Blueprint, uint32 Id)
{
	std::erase_if(Blueprint.Nodes, [Id](const FBlueprintNode& Node) { return Node.Id == Id; });
	for (FBlueprintNode& Node : Blueprint.Nodes)
	{
		std::erase_if(Node.Inputs, [Id](const auto& Input) { return Input.second.Node == Id; });
		std::erase_if(Node.Then, [Id](const auto& Exit) { return Exit.second.Node == Id; });
	}
}

std::vector<FBlueprintMenuEntry> MakeBlueprintMenu(const FBlueprint& Blueprint,
												   const FBlueprintContext& Context,
												   const std::optional<FGraphPinRef>& From)
{
	std::vector<FBlueprintMenuEntry> Entries = FMenuMaker(Blueprint, Context).Make();
	const FBlueprintNode* const Node = From ? Blueprint.FindNode(From->Node) : nullptr;
	if (Node == nullptr)
	{
		return Entries;
	}
	const FBlueprintPins Pins = GetBlueprintPins(Blueprint, *Node, Context);
	const FBlueprintPin* const Pin = FindPin(Pins, *From);
	if (Pin != nullptr)
	{
		std::erase_if(Entries,
					  [&](const FBlueprintMenuEntry& Entry)
					  {
						  const FBlueprintPins Own = GetBlueprintPins(Blueprint, Entry.Node, Context);
						  return FindFitting(Own, *Pin, From->bOutput) == nullptr;
					  });
	}
	return Entries;
}

uint32 AddBlueprintNode(FBlueprint& Blueprint,
						const FBlueprintContext& Context,
						FBlueprintNode Node,
						const glm::vec2& Position,
						const std::optional<FGraphPinRef>& From)
{
	Node.Id = Blueprint.MakeNodeId();
	Node.Position = Position;
	if (Node.Type == "CustomEvent")
	{
		const std::string& Name = Node.GetSetting("Name");
		Node.Settings["Name"] = MakeBlueprintName(Blueprint, Name.empty() ? "NewEvent" : Name);
	}
	const uint32 Id = Node.Id;
	Blueprint.Nodes.push_back(std::move(Node));
	const FBlueprintNode* const Other = From ? Blueprint.FindNode(From->Node) : nullptr;
	if (Other == nullptr)
	{
		return Id;
	}
	const FBlueprintPins Pins = GetBlueprintPins(Blueprint, *Other, Context);
	const FBlueprintPins Own = GetBlueprintPins(Blueprint, *Blueprint.FindNode(Id), Context);
	const FBlueprintPin* const Pin = FindPin(Pins, *From);
	const FBlueprintPin* const Fitting = Pin != nullptr ? FindFitting(Own, *Pin, From->bOutput) : nullptr;
	if (Fitting != nullptr)
	{
		ConnectBlueprintPins(Blueprint,
							 Context,
							 From->bOutput ? FGraphLink{From->Node, From->Pin, Id, Fitting->Name}
										   : FGraphLink{Id, Fitting->Name, From->Node, From->Pin});
	}
	return Id;
}

std::string CopyBlueprintNodes(const FBlueprint& Blueprint, std::span<const uint32> Nodes)
{
	const auto IsLeftOut = [Nodes](const auto& Link)
	{ return std::find(Nodes.begin(), Nodes.end(), Link.second.Node) == Nodes.end(); };
	FBlueprint Copied;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		if (std::find(Nodes.begin(), Nodes.end(), Node.Id) != Nodes.end())
		{
			FBlueprintNode& Copy = Copied.Nodes.emplace_back(Node);
			std::erase_if(Copy.Inputs, IsLeftOut);
			std::erase_if(Copy.Then, IsLeftOut);
		}
	}
	return Copied.Nodes.empty() ? std::string() : WriteJson(WriteBlueprint(Copied), /*bPretty*/ true);
}

std::vector<uint32> PasteBlueprintNodes(FBlueprint& Blueprint, std::string_view Text, const glm::vec2& Position)
{
	const std::optional<FJson> Json = ParseJson(Text);
	std::vector<std::string> Warnings;
	std::string Error;
	const std::optional<FBlueprint> Pasted = Json ? ReadBlueprint(*Json, Warnings, Error) : std::nullopt;
	if (!Pasted || Pasted->Nodes.empty())
	{
		return {};
	}
	glm::vec2 Corner = Pasted->Nodes.front().Position;
	for (const FBlueprintNode& Node : Pasted->Nodes)
	{
		Corner = glm::min(Corner, Node.Position);
	}
	std::vector<uint32> Ids;
	std::map<uint32, uint32> NewIds;
	for (const FBlueprintNode& Node : Pasted->Nodes)
	{
		FBlueprintNode New = Node;
		New.Id = Blueprint.MakeNodeId();
		New.Position = Position + Node.Position - Corner;
		if (New.Type == "CustomEvent")
		{
			New.Settings["Name"] = MakeBlueprintName(Blueprint, New.GetSetting("Name"));
		}
		NewIds[Node.Id] = New.Id;
		Ids.push_back(New.Id);
		Blueprint.Nodes.push_back(std::move(New));
	}
	for (const uint32 Id : Ids)
	{
		FBlueprintNode& New = *Blueprint.FindNode(Id);
		// A text that somebody has changed may name nodes that are not in it.
		const auto IsGone = [&NewIds](const auto& Link) { return !NewIds.contains(Link.second.Node); };
		std::erase_if(New.Inputs, IsGone);
		std::erase_if(New.Then, IsGone);
		for (auto& [Name, Link] : New.Inputs)
		{
			Link.Node = NewIds.at(Link.Node);
		}
		for (auto& [Name, Link] : New.Then)
		{
			Link.Node = NewIds.at(Link.Node);
		}
	}
	return Ids;
}

std::vector<uint32> DuplicateBlueprintNodes(FBlueprint& Blueprint, std::span<const uint32> Nodes)
{
	std::optional<glm::vec2> Corner;
	for (const uint32 Id : Nodes)
	{
		if (const FBlueprintNode* const Node = Blueprint.FindNode(Id))
		{
			Corner = Corner ? glm::min(*Corner, Node->Position) : Node->Position;
		}
	}
	return Corner ? PasteBlueprintNodes(Blueprint, CopyBlueprintNodes(Blueprint, Nodes), *Corner + glm::vec2(40.0f))
				  : std::vector<uint32>();
}

void RemoveLostPins(FBlueprint& Blueprint, const FBlueprintContext& Context, uint32 Id)
{
	FBlueprintNode* const Node = Blueprint.FindNode(Id);
	if (Node == nullptr)
	{
		return;
	}
	const FBlueprintPins Pins = GetBlueprintPins(Blueprint, *Node, Context);
	if (!Pins.Problem.empty())
	{
		// It may have all its pins again once that is put right.
		return;
	}
	const auto IsNoInput = [&Pins](const auto& Input) { return Pins.FindInput(Input.first) == nullptr; };
	std::erase_if(Node->Inputs, IsNoInput);
	std::erase_if(Node->Values, IsNoInput);
	std::erase_if(Node->Then, [&Pins](const auto& Exit) { return Pins.FindOutput(Exit.first) == nullptr; });
	for (FBlueprintNode& Other : Blueprint.Nodes)
	{
		std::erase_if(
			Other.Inputs,
			[&Pins, Id](const auto& Input)
			{ return Input.second.Node == Id && FindLinked(Pins.Outputs, Input.second.Pin, false) == nullptr; });
		std::erase_if(Other.Then,
					  [&Pins, Id](const auto& Exit)
					  { return Exit.second.Node == Id && FindLinked(Pins.Inputs, Exit.second.Pin, true) == nullptr; });
	}
}

void SetBlueprintSetting(FBlueprint& Blueprint,
						 const FBlueprintContext& Context,
						 uint32 Id,
						 const std::string& Setting,
						 const std::string& Value)
{
	FBlueprintNode* const Node = Blueprint.FindNode(Id);
	if (Node == nullptr)
	{
		return;
	}
	if (Value.empty())
	{
		Node->Settings.erase(Setting);
	}
	else
	{
		Node->Settings[Setting] = Value;
	}
	RemoveLostPins(Blueprint, Context, Id);
}

std::vector<std::string> ListBlueprintChoices(const FBlueprint& Blueprint,
											  const FBlueprintContext& Context,
											  const FProjectInput& Input,
											  const FBlueprintNode& Node,
											  const FBlueprintSettingType& Setting)
{
	std::vector<std::string> Names;
	const std::string ClassName = GetBlueprintSetting(Node, "Class");
	switch (Setting.Type)
	{
		case EBlueprintSetting::Text:
			break;
		case EBlueprintSetting::Choice:
			return SplitChoices(Setting.Choices);
		case EBlueprintSetting::Variable:
			return ListVariables(Blueprint, Context, ClassName, false, Node.Type == "SetVariable");
		case EBlueprintSetting::ListVariable:
			return ListVariables(
				Blueprint, Context, {}, true, FindBlueprintNodeType(Node.Type)->Use == EBlueprintNodeUse::Action);
		case EBlueprintSetting::CustomEvent:
			for (const FBlueprintNode& Each : Blueprint.Nodes)
			{
				if (Each.Type == "CustomEvent")
				{
					AddUnique(Names, Each.GetSetting("Name"));
				}
			}
			break;
		case EBlueprintSetting::NativeEvent:
			for (const FClassFunction* const Event : ListEvents(Blueprint, Context, EClassFunctionFlags::Event))
			{
				AddUnique(Names, Event->Name);
			}
			break;
		case EBlueprintSetting::ParentEvent:
			for (const FBlueprintNodeType& Kind : GetBlueprintNodeTypes())
			{
				if (Kind.Use == EBlueprintNodeUse::Event && FindParentEvent(Blueprint, Kind.Name, Context))
				{
					Names.emplace_back(Kind.Name);
				}
			}
			for (const EClassFunctionFlags Flag : {EClassFunctionFlags::Event, EClassFunctionFlags::Blueprint})
			{
				for (const FClassFunction* const Event : ListEvents(Blueprint, Context, Flag))
				{
					AddUnique(Names, Event->Name);
				}
			}
			break;
		case EBlueprintSetting::Class:
			if (Context.Classes != nullptr)
			{
				for (const UClass* const Class : Context.Classes->GetClasses())
				{
					Names.push_back(Class->GetName());
				}
			}
			break;
		case EBlueprintSetting::Function:
		{
			const bool bOwn = ClassName.empty() || ClassName == Context.ClassName;
			for (const FBlueprintNode& Each : Blueprint.Nodes)
			{
				if (bOwn && Each.Type == "CustomEvent")
				{
					AddUnique(Names, Each.GetSetting("Name"));
				}
			}
			if (const UClass* const Class = FindClass(Context, bOwn ? Blueprint.Parent : ClassName))
			{
				for (const FClassFunction* const Function : Class->GetFunctions())
				{
					if (Function->HasFlag(EClassFunctionFlags::Callable))
					{
						AddUnique(Names, Function->Name);
					}
				}
			}
			break;
		}
		case EBlueprintSetting::Component:
			if (Context.Types != nullptr)
			{
				for (const std::unique_ptr<FComponentTypeInfo>& Type : Context.Types->GetComponentTypes())
				{
					Names.push_back(Type->Name);
				}
			}
			break;
		case EBlueprintSetting::ComponentProperty:
		{
			const FComponentTypeInfo* const Type =
				Context.Types != nullptr ? Context.Types->FindComponentType(GetBlueprintSetting(Node, "Component"))
										 : nullptr;
			if (Type != nullptr)
			{
				for (const FPropertyInfo& Property : Type->Properties)
				{
					if (GetValueType(Property))
					{
						Names.push_back(Property.Name);
					}
				}
			}
			break;
		}
		case EBlueprintSetting::Action:
			for (const FInputActionKey& Action : Input.Actions)
			{
				AddUnique(Names, Action.Name);
			}
			break;
		case EBlueprintSetting::Axis:
			for (const FInputAxisKey& Axis : Input.Axes)
			{
				AddUnique(Names, Axis.Name);
			}
			break;
		case EBlueprintSetting::Key:
			for (const FKey& Key : FKey::GetAll())
			{
				if (!Key.IsAxis())
				{
					Names.push_back(Key.GetName());
				}
			}
			break;
	}
	return Names;
}

std::string MakeBlueprintName(const FBlueprint& Blueprint, const std::string& Base)
{
	const auto IsTaken = [&Blueprint](const std::string& Name)
	{ return Blueprint.FindVariable(Name) != nullptr || Blueprint.FindCustomEvent(Name) != nullptr; };
	std::string Name = Base;
	for (int32 Number = 2; IsTaken(Name); ++Number)
	{
		Name = Base + std::to_string(Number);
	}
	return Name;
}

void RenameBlueprintVariable(FBlueprint& Blueprint, const std::string& Name, const std::string& NewName)
{
	for (FBlueprintVariable& Variable : Blueprint.Variables)
	{
		if (Variable.Name == Name)
		{
			Variable.Name = NewName;
		}
	}
	for (FBlueprintNode& Node : Blueprint.Nodes)
	{
		const auto Setting = Node.Settings.find("Variable");
		if (Setting != Node.Settings.end() && Setting->second == Name && Node.GetSetting("Class").empty())
		{
			Setting->second = NewName;
		}
	}
}

std::vector<uint32> FindBlueprintCalls(const FBlueprint& Blueprint, const std::string& Event)
{
	std::vector<uint32> Calls;
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		if (Node.Type == "Call" && Node.GetSetting("Class").empty() && Node.GetSetting("Function") == Event)
		{
			Calls.push_back(Node.Id);
		}
	}
	return Calls;
}

void RenameBlueprintParameter(FBlueprint& Blueprint, uint32 Event, size_t Index, const std::string& NewName)
{
	FBlueprintNode& Node = *Blueprint.FindNode(Event);
	const std::string Name = std::exchange(Node.Parameters[Index].Name, NewName);
	for (FBlueprintNode& Other : Blueprint.Nodes)
	{
		for (auto& [Input, Link] : Other.Inputs)
		{
			if (Link.Node == Event && Link.Pin == Name)
			{
				Link.Pin = NewName;
			}
		}
	}
	for (const uint32 Id : FindBlueprintCalls(Blueprint, Node.GetSetting("Name")))
	{
		FBlueprintNode& Call = *Blueprint.FindNode(Id);
		if (auto Input = Call.Inputs.extract(Name); !Input.empty())
		{
			Input.key() = NewName;
			Call.Inputs.insert(std::move(Input));
		}
		if (auto Value = Call.Values.extract(Name); !Value.empty())
		{
			Value.key() = NewName;
			Call.Values.insert(std::move(Value));
		}
	}
}

void RenameBlueprintEvent(FBlueprint& Blueprint, const std::string& Name, const std::string& NewName)
{
	for (FBlueprintNode& Node : Blueprint.Nodes)
	{
		const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
		if (Type == nullptr)
		{
			continue;
		}
		if (Node.Type == "CustomEvent" && Node.GetSetting("Name") == Name)
		{
			Node.Settings["Name"] = NewName;
			continue;
		}
		for (const FBlueprintSettingType& Setting : Type->Settings)
		{
			const bool bNamesEvent = Setting.Type == EBlueprintSetting::CustomEvent ||
									 (Setting.Type == EBlueprintSetting::Function && Node.GetSetting("Class").empty());
			if (bNamesEvent && Node.GetSetting(Setting.Name) == Name)
			{
				Node.Settings[Setting.Name] = NewName;
			}
		}
	}
}
