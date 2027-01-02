#include "Gameplay/Blueprint.h"

#include "Core/PathUtf8.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <set>
#include <utility>

namespace
{
/** What a node has in a file besides its settings. */
constexpr std::array<std::string_view, 7> NodeKeys = {
	"Id", "Type", "Position", "Inputs", "Values", "Then", "Parameters"};
constexpr const char* MainExit = "Then";

/** "3.Result", "3" or 3. */
std::optional<FBlueprintLink> ReadLink(const FJson& Json)
{
	if (Json.is_number_integer() && Json.get<int64>() > 0 && Json.get<int64>() <= 0xffffffffll)
	{
		return FBlueprintLink{static_cast<uint32>(Json.get<int64>()), {}};
	}
	if (!Json.is_string())
	{
		return std::nullopt;
	}
	const std::string& Text = Json.get_ref<const std::string&>();
	const size_t Dot = std::min(Text.find('.'), Text.size());
	FBlueprintLink Link;
	const auto [End, Error] = std::from_chars(Text.data(), Text.data() + Dot, Link.Node);
	if (Error != std::errc() || End != Text.data() + Dot || Link.Node == 0)
	{
		return std::nullopt;
	}
	Link.Pin = Text.substr(std::min(Dot + 1, Text.size()));
	return Link;
}

FJson WriteLink(const FBlueprintLink& Link)
{
	return std::to_string(Link.Node) + (Link.Pin.empty() ? std::string() : "." + Link.Pin);
}

std::string ReadText(const FJson& Json, const char* Key)
{
	const auto Found = Json.find(Key);
	return Found != Json.end() && Found->is_string() ? Found->get<std::string>() : std::string();
}

/** The members of an object that Json has under a key, or none. */
const FJson&
FindObject(const FJson& Json, const char* Key, const std::string& Owner, std::vector<std::string>& Warnings)
{
	static const FJson Nothing = FJson::object();
	const auto Found = Json.find(Key);
	if (Found == Json.end())
	{
		return Nothing;
	}
	if (!Found->is_object())
	{
		Warnings.push_back(Owner + "'s " + Key + " must be an object");
		return Nothing;
	}
	return *Found;
}

void ReadLinks(const FJson& Json,
			   const std::string& Owner,
			   std::map<std::string, FBlueprintLink>& OutLinks,
			   std::vector<std::string>& OutWarnings)
{
	for (const auto& [Name, Value] : Json.items())
	{
		if (std::optional<FBlueprintLink> Link = ReadLink(Value))
		{
			OutLinks[Name] = std::move(*Link);
		}
		else
		{
			OutWarnings.push_back(Owner + "'s " + Name +
								  R"( must name a node, or a node and its pin, as "3" or "3.Result" do)");
		}
	}
}

std::optional<FValueType> ReadType(const FJson& Json, const std::string& Owner, std::vector<std::string>& OutWarnings)
{
	const std::string Name = ReadText(Json, "Type");
	std::optional<FValueType> Type = FindValueType(Name);
	if (!Type)
	{
		std::string Known;
		for (const FValueType& Each : GetValueTypes())
		{
			Known += (Known.empty() ? "" : ", ") + LexToString(Each);
		}
		OutWarnings.push_back(Owner + " has no type called \"" + Name + "\". There are " + Known +
							  ", and lists of them, such as Float[]");
	}
	return Type;
}

void ReadParameters(const FJson& Json,
					const std::string& Owner,
					std::vector<FBlueprintParameter>& OutParameters,
					std::vector<std::string>& OutWarnings)
{
	const auto Found = Json.find("Parameters");
	if (Found == Json.end())
	{
		return;
	}
	if (!Found->is_array())
	{
		OutWarnings.push_back(Owner + "'s Parameters must be a list");
		return;
	}
	for (const FJson& Entry : *Found)
	{
		const std::string Name = Entry.is_object() ? ReadText(Entry, "Name") : std::string();
		const std::string What = Owner + "'s parameter " + Name;
		const bool bKnown =
			std::any_of(OutParameters.begin(),
						OutParameters.end(),
						[&Name](const FBlueprintParameter& Parameter) { return Parameter.Name == Name; });
		if (const std::string Problem = bKnown ? "there is another of that name" : CheckBlueprintName(Name);
			!Problem.empty())
		{
			OutWarnings.push_back(What + " is left out: " + Problem);
		}
		else if (const std::optional<FValueType> Type = ReadType(Entry, What, OutWarnings))
		{
			OutParameters.push_back({Name, *Type});
		}
	}
}

std::optional<FBlueprintNode>
ReadNode(const FJson& Json, const std::set<uint32>& TakenIds, std::vector<std::string>& OutWarnings)
{
	const std::optional<FBlueprintLink> Id =
		Json.is_object() && Json.contains("Id") ? ReadLink(Json["Id"]) : std::nullopt;
	if (!Id || !Id->Pin.empty())
	{
		OutWarnings.emplace_back("A node without an Id, a number from 1 on, is left out");
		return std::nullopt;
	}
	const std::string Owner = "Node " + std::to_string(Id->Node);
	if (TakenIds.contains(Id->Node))
	{
		OutWarnings.push_back(Owner + " is there twice: the second one is left out");
		return std::nullopt;
	}
	FBlueprintNode Node;
	Node.Id = Id->Node;
	Node.Type = ReadText(Json, "Type");
	if (Node.Type.empty())
	{
		OutWarnings.push_back(Owner + " has no Type and is left out");
		return std::nullopt;
	}
	if (const auto Position = Json.find("Position"); Position != Json.end())
	{
		if (Position->is_array() && Position->size() == 2 && (*Position)[0].is_number() && (*Position)[1].is_number())
		{
			Node.Position = glm::vec2((*Position)[0].get<float>(), (*Position)[1].get<float>());
		}
		else
		{
			OutWarnings.push_back(Owner + "'s Position must be two numbers");
		}
	}
	ReadLinks(FindObject(Json, "Inputs", Owner, OutWarnings), Owner, Node.Inputs, OutWarnings);
	for (const auto& [Name, Value] : FindObject(Json, "Values", Owner, OutWarnings).items())
	{
		Node.Values[Name] = Value;
	}
	if (const auto Then = Json.find("Then"); Then != Json.end())
	{
		FJson Exits = FJson::object();
		Exits[MainExit] = *Then;
		ReadLinks(Then->is_object() ? *Then : Exits, Owner, Node.Then, OutWarnings);
	}
	ReadParameters(Json, Owner, Node.Parameters, OutWarnings);
	for (const auto& [Name, Value] : Json.items())
	{
		if (std::find(NodeKeys.begin(), NodeKeys.end(), Name) != NodeKeys.end())
		{
			continue;
		}
		if (Value.is_string())
		{
			Node.Settings[Name] = Value.get<std::string>();
		}
		else
		{
			OutWarnings.push_back(Owner + "'s " + Name + " must be a text");
		}
	}
	return Node;
}

void ReadVariables(const FJson& List, FBlueprint& Blueprint, std::vector<std::string>& OutWarnings)
{
	for (const FJson& Entry : List)
	{
		FBlueprintVariable Variable;
		Variable.Name = Entry.is_object() ? ReadText(Entry, "Name") : std::string();
		const std::string What = "The variable " + Variable.Name;
		if (const std::string Problem = Blueprint.FindVariable(Variable.Name) != nullptr
											? "there is another of that name"
											: CheckBlueprintName(Variable.Name);
			!Problem.empty())
		{
			OutWarnings.push_back(What + " is left out: " + Problem);
			continue;
		}
		const std::optional<FValueType> Type = ReadType(Entry, What, OutWarnings);
		if (!Type)
		{
			continue;
		}
		Variable.Type = *Type;
		Variable.Description = ReadText(Entry, "Description");
		if (const auto Default = Entry.find("Default"); Default != Entry.end())
		{
			Variable.Default = *Default;
		}
		if (const auto Editable = Entry.find("Editable"); Editable != Entry.end())
		{
			if (!Editable->is_boolean())
			{
				OutWarnings.push_back(What + "'s Editable must be true or false");
			}
			else if (Editable->get<bool>() && Variable.Type.bList)
			{
				OutWarnings.push_back(What + " cannot be Editable: the editor does not show lists");
			}
			else
			{
				Variable.bEditable = Editable->get<bool>();
			}
		}
		Blueprint.Variables.push_back(std::move(Variable));
	}
}

/** A place without digits behind the point that nobody needs: nodes are on a grid. */
FJson WriteCoordinate(float Number)
{
	const float Rounded = std::round(Number);
	return std::abs(Rounded) < 1.0e9f ? FJson(static_cast<int64>(Rounded)) : FJson(0);
}

FJson WriteNode(const FBlueprintNode& Node)
{
	FJson Json = FJson::object();
	Json["Id"] = Node.Id;
	Json["Type"] = Node.Type;
	for (const auto& [Name, Value] : Node.Settings)
	{
		Json[Name] = Value;
	}
	Json["Position"] = FJson::array({WriteCoordinate(Node.Position.x), WriteCoordinate(Node.Position.y)});
	if (!Node.Parameters.empty())
	{
		FJson& List = Json["Parameters"] = FJson::array();
		for (const FBlueprintParameter& Parameter : Node.Parameters)
		{
			FJson Entry = FJson::object();
			Entry["Name"] = Parameter.Name;
			Entry["Type"] = LexToString(Parameter.Type);
			List.push_back(std::move(Entry));
		}
	}
	for (const auto& [Name, Link] : Node.Inputs)
	{
		Json["Inputs"][Name] = WriteLink(Link);
	}
	for (const auto& [Name, Value] : Node.Values)
	{
		Json["Values"][Name] = Value;
	}
	if (Node.Then.size() == 1 && Node.Then.begin()->first == MainExit)
	{
		Json["Then"] = WriteLink(Node.Then.begin()->second);
		return Json;
	}
	for (const auto& [Name, Link] : Node.Then)
	{
		Json["Then"][Name] = WriteLink(Link);
	}
	return Json;
}

const FJson* FindList(const FJson& Json, const char* Key, std::vector<std::string>& OutWarnings)
{
	const auto Found = Json.find(Key);
	if (Found == Json.end())
	{
		return nullptr;
	}
	if (!Found->is_array())
	{
		OutWarnings.push_back(std::string(Key) + " must be a list");
		return nullptr;
	}
	return &*Found;
}
} // namespace

const std::string& FBlueprintNode::GetSetting(std::string_view Name) const
{
	static const std::string Nothing;
	const auto Found =
		std::find_if(Settings.begin(), Settings.end(), [Name](const auto& Setting) { return Setting.first == Name; });
	return Found != Settings.end() ? Found->second : Nothing;
}

FBlueprintNode* FBlueprint::FindNode(uint32 Id)
{
	return const_cast<FBlueprintNode*>(std::as_const(*this).FindNode(Id));
}

const FBlueprintNode* FBlueprint::FindNode(uint32 Id) const
{
	const auto Found =
		std::find_if(Nodes.begin(), Nodes.end(), [Id](const FBlueprintNode& Node) { return Node.Id == Id; });
	return Found != Nodes.end() ? &*Found : nullptr;
}

const FBlueprintVariable* FBlueprint::FindVariable(std::string_view Name) const
{
	const auto Found = std::find_if(Variables.begin(),
									Variables.end(),
									[Name](const FBlueprintVariable& Variable) { return Variable.Name == Name; });
	return Found != Variables.end() ? &*Found : nullptr;
}

const FBlueprintNode* FBlueprint::FindCustomEvent(std::string_view Name) const
{
	const auto Found =
		std::find_if(Nodes.begin(),
					 Nodes.end(),
					 [Name](const FBlueprintNode& Node)
					 { return Node.Type == "CustomEvent" && Node.GetSetting("Name") == Name && !Name.empty(); });
	return Found != Nodes.end() ? &*Found : nullptr;
}

uint32 FBlueprint::MakeNodeId() const
{
	uint32 Highest = 0;
	for (const FBlueprintNode& Node : Nodes)
	{
		Highest = std::max(Highest, Node.Id);
	}
	if (Highest < 0xffffffffu)
	{
		return Highest + 1;
	}
	uint32 Id = 1;
	while (FindNode(Id) != nullptr)
	{
		++Id;
	}
	return Id;
}

std::optional<FBlueprint> ReadBlueprint(const FJson& Json, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	if (!Json.is_object() || ReadText(Json, "Format") != FBlueprint::FormatName)
	{
		OutError = std::string("it is no Blueprint (its Format is not ") + FBlueprint::FormatName + ")";
		return std::nullopt;
	}
	const auto Version = Json.find("Version");
	if (Version == Json.end() || !Version->is_number_integer() || Version->get<int64>() < 1 ||
		Version->get<int64>() > FBlueprint::FormatVersion)
	{
		OutError = "its Version is none that this engine can read";
		return std::nullopt;
	}
	FBlueprint Blueprint;
	if (std::string Parent = ReadText(Json, "Parent"); !Parent.empty())
	{
		Blueprint.Parent = std::move(Parent);
	}
	Blueprint.Description = ReadText(Json, "Description");
	for (const auto& [Name, Value] : FindObject(Json, "Defaults", "The Blueprint", OutWarnings).items())
	{
		Blueprint.Defaults[Name] = Value;
	}
	if (const FJson* const Variables = FindList(Json, "Variables", OutWarnings))
	{
		ReadVariables(*Variables, Blueprint, OutWarnings);
	}
	if (const FJson* const Nodes = FindList(Json, "Nodes", OutWarnings))
	{
		std::set<uint32> Ids;
		for (const FJson& Entry : *Nodes)
		{
			if (std::optional<FBlueprintNode> Node = ReadNode(Entry, Ids, OutWarnings))
			{
				Ids.insert(Node->Id);
				Blueprint.Nodes.push_back(std::move(*Node));
			}
		}
	}
	return Blueprint;
}

std::optional<FBlueprint>
LoadBlueprint(const std::filesystem::path& File, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	const std::optional<FJson> Json = LoadJsonFile(File, &OutError);
	return Json ? ReadBlueprint(*Json, OutWarnings, OutError) : std::nullopt;
}

FJson WriteBlueprint(const FBlueprint& Blueprint)
{
	FJson Json = FJson::object();
	Json["Format"] = FBlueprint::FormatName;
	Json["Version"] = FBlueprint::FormatVersion;
	Json["Parent"] = Blueprint.Parent;
	if (!Blueprint.Description.empty())
	{
		Json["Description"] = Blueprint.Description;
	}
	for (const auto& [Name, Value] : Blueprint.Defaults)
	{
		Json["Defaults"][Name] = Value;
	}
	FJson& Variables = Json["Variables"] = FJson::array();
	for (const FBlueprintVariable& Variable : Blueprint.Variables)
	{
		FJson Entry = FJson::object();
		Entry["Name"] = Variable.Name;
		Entry["Type"] = LexToString(Variable.Type);
		if (!Variable.Default.is_null())
		{
			Entry["Default"] = Variable.Default;
		}
		if (Variable.bEditable)
		{
			Entry["Editable"] = true;
		}
		if (!Variable.Description.empty())
		{
			Entry["Description"] = Variable.Description;
		}
		Variables.push_back(std::move(Entry));
	}
	FJson& Nodes = Json["Nodes"] = FJson::array();
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		Nodes.push_back(WriteNode(Node));
	}
	return Json;
}

std::string CheckBlueprintName(std::string_view Name)
{
	const auto IsLetter = [](char Character)
	{ return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') || Character == '_'; };
	const auto IsDigit = [](char Character) { return Character >= '0' && Character <= '9'; };
	if (Name.empty())
	{
		return "it needs a name";
	}
	const bool bFits = IsLetter(Name.front()) &&
					   std::all_of(Name.begin(),
								   Name.end(),
								   [&](char Character) { return IsLetter(Character) || IsDigit(Character); });
	return bFits ? std::string() : "a name has letters without accents, digits and \"_\", and begins with a letter";
}

std::string GetBlueprintClassName(const std::filesystem::path& File)
{
	return PathToUtf8(File.stem());
}
