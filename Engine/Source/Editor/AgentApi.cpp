#include "Editor/AgentApi.h"

#include "Core/AnimationAssets.h"
#include "Core/AnimationEvents.h"
#include "Core/AnimationImport.h"
#include "Core/Components.h"
#include "Core/ImageIO.h"
#include "Core/MeshImport.h"
#include "Core/PathUtf8.h"
#include "Core/SceneSerializer.h"
#include "Core/WidgetLayout.h"
#include "Editor/Editor.h"
#include "Editor/LandscapeEditing.h"
#include "Editor/LandscapePanel.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <exception>
#include <fstream>
#include <istream>
#include <iterator>
#include <limits>
#include <ostream>
#include <system_error>

namespace
{
// ---- Arguments ----

/** The argument, or null when it is absent or null. */
const FJson* FindArgument(const FJson& Args, const char* Name)
{
	const auto Found = Args.find(Name);
	return Found == Args.end() || Found->is_null() ? nullptr : &*Found;
}

bool ReadString(FAgentCall& Call, const char* Name, std::string& Out, bool bRequired)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return !bRequired || Call.Fail(std::string("\"") + Name + "\" is required");
	}
	if (!Value->is_string())
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a string");
	}
	Out = Value->get<std::string>();
	return true;
}

bool ReadBool(FAgentCall& Call, const char* Name, bool& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	if (!Value->is_boolean())
	{
		return Call.Fail(std::string("\"") + Name + "\" must be true or false");
	}
	Out = Value->get<bool>();
	return true;
}

bool ReadInteger(FAgentCall& Call, const char* Name, int64 Min, int64 Max, int64& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	if (!Value->is_number_integer() || Value->get<int64>() < Min || Value->get<int64>() > Max)
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a whole number from " + std::to_string(Min) + " to " +
						 std::to_string(Max));
	}
	Out = Value->get<int64>();
	return true;
}

bool ReadNumber(FAgentCall& Call, const char* Name, double Min, double Max, double& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	const double Number = Value->is_number() ? Value->get<double>() : -1.0;
	if (!Value->is_number() || !(Number >= Min && Number <= Max))
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a number from " + std::to_string(Min) + " to " +
						 std::to_string(Max));
	}
	Out = Number;
	return true;
}

// ---- Schemas ----

FJson Property(const char* Type, const char* Description)
{
	return FJson{{"type", Type}, {"description", Description}};
}

FJson PlaceProperty(const char* Description)
{
	return FJson{
		{"type", {"array", "string"}},
		{"items", {{"type", "number"}}},
		{"description",
		 std::string(Description) + ": a place in the world, [x, y, z] in metres, or an entity that is there"}};
}

FJson EntityProperty(const char* Description)
{
	return Property("string",
					(std::string(Description) +
					 ". An entity reference: \"#<index>.<generation>\" as responses give it, "
					 "or a path of names from a root such as \"Board/Cell\"")
						.c_str());
}

FJson ComponentsProperty(const char* Description)
{
	return FJson{{"type", "object"},
				 {"description",
				  std::string(Description) +
					  ". Component name to an object of property values, in the scene file format "
					  "(ListComponentTypes lists them); entity values are entity references"}};
}

/** An object schema with the given properties, of which those in Required must be given. */
FJson Arguments(std::vector<std::pair<const char*, FJson>> Properties = {}, std::vector<const char*> Required = {})
{
	FJson Schema{{"type", "object"}, {"properties", FJson::object()}};
	for (auto& [Name, Value] : Properties)
	{
		Schema["properties"][Name] = std::move(Value);
	}
	if (!Required.empty())
	{
		FJson List = FJson::array();
		for (const char* Name : Required)
		{
			List.push_back(Name);
		}
		Schema["required"] = std::move(List);
	}
	return Schema;
}

// ---- Landscapes ----

constexpr std::array<std::pair<const char*, ELandscapeTool>, 6> LandscapeTools = {{
	{"Raise", ELandscapeTool::Raise},
	{"Lower", ELandscapeTool::Lower},
	{"Smooth", ELandscapeTool::Smooth},
	{"Flatten", ELandscapeTool::Flatten},
	{"Noise", ELandscapeTool::Noise},
	{"Paint", ELandscapeTool::Paint},
}};

/** Places as seen from above, [[x, z], ...]. Nothing with the call's error set for anything else. */
std::optional<std::vector<glm::vec2>> ReadPlacesAlongGround(FAgentCall& Call, const char* Name)
{
	std::vector<glm::vec2> Places;
	const FJson* const List = FindArgument(Call.Args, Name);
	bool bValid = List != nullptr && List->is_array();
	for (size_t Index = 0; bValid && Index < List->size(); ++Index)
	{
		const FJson& Place = (*List)[Index];
		bValid = Place.is_array() && Place.size() == 2 && Place[0].is_number() && Place[1].is_number();
		if (bValid)
		{
			Places.emplace_back(Place[0].get<float>(), Place[1].get<float>());
		}
	}
	if (!bValid || Places.empty())
	{
		Call.Fail(std::string("\"") + Name + "\" must be a list of places in the world along X and Z: [[x, z], ...]");
		return std::nullopt;
	}
	return Places;
}

/** One use of a brush, as EditLandscape is given it, with the lengths and heights of the world. */
struct FLandscapeStroke
{
	FLandscapeBrush Brush;
	/** Empty for all of the ground. */
	std::vector<glm::vec2> Way;
	/** Flatten brings the ground to the height that it has where the way begins. */
	bool bOwnHeight = false;
};

bool ReadLandscapeStroke(FAgentCall& Call, FLandscapeStroke& Out)
{
	constexpr double Far = 100000.0;
	std::string ToolName;
	if (!ReadString(Call, "Tool", ToolName, true))
	{
		return false;
	}
	const auto Tool = std::find_if(
		LandscapeTools.begin(), LandscapeTools.end(), [&](const auto& Entry) { return Entry.first == ToolName; });
	if (Tool == LandscapeTools.end())
	{
		return Call.Fail("\"Tool\" must be Raise, Lower, Smooth, Flatten, Noise or Paint, not \"" + ToolName + "\"");
	}
	FLandscapeBrush& Brush = Out.Brush;
	Brush.Tool = Tool->second;
	const bool bEverywhere = FindArgument(Call.Args, "Way") == nullptr;
	if (!bEverywhere)
	{
		const std::optional<std::vector<glm::vec2>> Way = ReadPlacesAlongGround(Call, "Way");
		if (!Way)
		{
			return false;
		}
		Out.Way = *Way;
	}
	double Radius = static_cast<double>(Brush.Radius);
	double Falloff = static_cast<double>(Brush.Falloff);
	double Amount = 1.0;
	double Height = 0.0;
	double EndHeight = 0.0;
	double NoiseSize = static_cast<double>(Brush.NoiseSize);
	double MinSlope = 0.0;
	double MaxSlope = 90.0;
	int64 Seed = 0;
	int64 Layer = 1;
	if (!ReadNumber(Call, "Radius", 0.1, Far, Radius) || !ReadNumber(Call, "Falloff", 0.0, 1.0, Falloff) ||
		!ReadNumber(Call, "Amount", 0.0, Far, Amount) || !ReadNumber(Call, "Height", -Far, Far, Height) ||
		!ReadNumber(Call, "EndHeight", -Far, Far, EndHeight) || !ReadNumber(Call, "NoiseSize", 0.1, Far, NoiseSize) ||
		!ReadNumber(Call, "MinSlope", 0.0, 90.0, MinSlope) || !ReadNumber(Call, "MaxSlope", 0.0, 90.0, MaxSlope) ||
		!ReadInteger(Call, "Seed", 0, std::numeric_limits<int32>::max(), Seed) ||
		!ReadInteger(Call, "Layer", 1, NumLandscapeLayers, Layer))
	{
		return false;
	}
	if (Brush.Tool == ELandscapeTool::Paint && FindArgument(Call.Args, "Layer") == nullptr)
	{
		return Call.Fail("\"Layer\" is required to paint: from 1 to 4");
	}
	Brush.Radius = static_cast<float>(bEverywhere ? 1000.0 * Far : Radius);
	Brush.Falloff = static_cast<float>(bEverywhere ? 0.0 : Falloff);
	Brush.Amount = static_cast<float>(Amount);
	Brush.Height = static_cast<float>(Height);
	if (FindArgument(Call.Args, "EndHeight") != nullptr)
	{
		Brush.EndHeight = static_cast<float>(EndHeight);
	}
	Brush.NoiseSize = static_cast<float>(NoiseSize);
	Brush.Seed = static_cast<uint32>(Seed);
	Brush.Layer = static_cast<uint32>(Layer - 1);
	Brush.MinSlope = static_cast<float>(MinSlope);
	Brush.MaxSlope = static_cast<float>(MaxSlope);
	Out.bOwnHeight = Brush.Tool == ELandscapeTool::Flatten && FindArgument(Call.Args, "Height") == nullptr;
	if (Out.bOwnHeight && bEverywhere)
	{
		return Call.Fail("Flatten needs a \"Height\", or a \"Way\" that begins at the height that is meant");
	}
	return true;
}

/** The place of the ground at X and Z of the world, in the world, or nothing beside it. */
std::optional<glm::vec3> FindGround(const FLandscape& Ground, const glm::mat4& World, const glm::vec2& Place)
{
	const glm::vec2 Local = ToLandscapeSpace(World, Place);
	const std::optional<float> Height = Ground.GetHeight(Local);
	return Height ? std::optional(glm::vec3(World * glm::vec4(Local.x, *Height, Local.y, 1.0f))) : std::nullopt;
}

/** How large some ground is and where its lowest and highest places are, in the world. */
void DescribeGround(const FLandscape& Ground, const glm::mat4& World, FJson& Result)
{
	const FBounds Bounds = Ground.GetBounds();
	const glm::vec2 Extent = Ground.GetExtent();
	const auto GetHeight = [&World](float Height) { return (World * glm::vec4(0.0f, Height, 0.0f, 1.0f)).y; };
	Result["Extent"] =
		FJson::array({Extent.x * glm::length(glm::vec3(World[0])), Extent.y * glm::length(glm::vec3(World[2]))});
	Result["MinHeight"] = GetHeight(Bounds.Min.y);
	Result["MaxHeight"] = GetHeight(Bounds.Max.y);
}

// ---- Scene helpers ----

std::string GetName(const FScene& Scene, FEntity Entity)
{
	const FNameComponent* Name = Scene.GetRegistry().FindComponent<FNameComponent>(Entity);
	return Name != nullptr ? Name->Name : std::string();
}

std::vector<FEntity> CollectSubtree(const FScene& Scene, FEntity Root)
{
	std::vector<FEntity> Entities{Root};
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		const std::vector<FEntity>& Children = Scene.GetChildren(Entities[Index]);
		Entities.insert(Entities.end(), Children.begin(), Children.end());
	}
	return Entities;
}

std::optional<ELogVerbosity> ParseVerbosity(const std::string& Text)
{
	for (const ELogVerbosity Verbosity : {ELogVerbosity::Fatal,
										  ELogVerbosity::Error,
										  ELogVerbosity::Warning,
										  ELogVerbosity::Log,
										  ELogVerbosity::Verbose})
	{
		if (Text == LexToString(Verbosity))
		{
			return Verbosity;
		}
	}
	return std::nullopt;
}

/** The log lines from absolute index Since on (the log's first line has index 0 until the log is cleared). */
FJson ReadLog(const FEditorLog& Log, size_t Since, ELogVerbosity MaxVerbosity, const char* Category, size_t& OutNext)
{
	FJson Lines = FJson::array();
	size_t Index = Log.GetNumDropped();
	Log.ForEach(
		[&](const FEditorLogLine& Line)
		{
			if (Index++ >= Since && Line.Verbosity <= MaxVerbosity &&
				(Category == nullptr || Line.Category == Category))
			{
				Lines.push_back(FJson{{"Verbosity", LexToString(Line.Verbosity)},
									  {"Category", Line.Category},
									  {"Message", Line.Message}});
			}
		});
	OutNext = Index;
	return Lines;
}

/** Says which scene plays when it is not the one that is edited. */
void AddPlayScene(FEditor& Editor, FJson& Result)
{
	if (Editor.GetSession().IsPlayingOtherScene())
	{
		Result["PlayingScene"] = Editor.GetPlayScenePath();
	}
}
} // namespace

// ---- Entity references ----

std::string FAgentApi::MakeEntityReference(FEntity Entity)
{
	return "#" + std::to_string(Entity.Index) + "." + std::to_string(Entity.Generation);
}

std::string FAgentApi::GetEntityPath(const FScene& Scene, FEntity Entity)
{
	std::string Path = GetName(Scene, Entity);
	for (FEntity Parent = Scene.GetParent(Entity); !Parent.IsNull(); Parent = Scene.GetParent(Parent))
	{
		Path = GetName(Scene, Parent) + "/" + Path;
	}
	return Path;
}

std::optional<FEntity> FAgentApi::FindEntity(const FScene& Scene, const FJson& Reference, std::string& OutError)
{
	if (!Reference.is_string())
	{
		OutError = "an entity reference must be a string";
		return std::nullopt;
	}
	const std::string& Text = Reference.get_ref<const std::string&>();
	if (!Text.empty() && Text[0] == '#')
	{
		const size_t Dot = Text.find('.');
		FEntity Entity;
		const char* End = Text.data() + Text.size();
		const auto [IndexEnd, IndexError] =
			std::from_chars(Text.data() + 1, Text.data() + std::min(Dot, Text.size()), Entity.Index);
		const bool bParsed = Dot != std::string::npos && IndexError == std::errc() && IndexEnd == Text.data() + Dot &&
							 std::from_chars(Text.data() + Dot + 1, End, Entity.Generation).ptr == End &&
							 Dot + 1 < Text.size();
		if (!bParsed)
		{
			OutError = "\"" + Text + "\" is not an entity reference: use \"#<index>.<generation>\" or a path of names";
			return std::nullopt;
		}
		if (!Scene.GetRegistry().IsValid(Entity))
		{
			OutError = "no entity is " + Text +
					   " (handles change when the scene is rebuilt by undo, redo, opening it or stopping play; a "
					   "path of names does not)";
			return std::nullopt;
		}
		return Entity;
	}

	std::vector<FEntity> Candidates = Scene.GetRoots();
	FEntity Found = NullEntity;
	std::string Walked;
	size_t Start = 0;
	for (;;)
	{
		const size_t Slash = Text.find('/', Start);
		const std::string Name = Text.substr(Start, Slash == std::string::npos ? std::string::npos : Slash - Start);
		if (Name.empty())
		{
			OutError = "\"" + Text + "\" is not an entity reference: a path of names has no empty names";
			return std::nullopt;
		}
		const auto Match =
			std::find_if(Candidates.begin(),
						 Candidates.end(),
						 [&Scene, &Name](FEntity Candidate) { return GetName(Scene, Candidate) == Name; });
		if (Match == Candidates.end())
		{
			OutError = "no entity is called \"" + Name + "\"" +
					   (Walked.empty() ? std::string(" at the root") : " under \"" + Walked + "\"");
			return std::nullopt;
		}
		Found = *Match;
		Walked += (Walked.empty() ? "" : "/") + Name;
		if (Slash == std::string::npos)
		{
			return Found;
		}
		Candidates = Scene.GetChildren(Found);
		Start = Slash + 1;
	}
}

// ---- Running commands ----

FAgentApi::FAgentApi(FEditor& InEditor) : Editor(InEditor)
{
	AddSceneCommands();
	AddEditCommands();
	AddLandscapeCommands();
	AddFileAndPlayCommands();
	AddCodeCommands();
}

void FAgentApi::Add(
	std::string Name, std::string Description, FJson InArguments, bool bEdits, std::function<bool(FAgentCall&)> Run)
{
	Commands.push_back({std::move(Name), std::move(Description), std::move(InArguments), bEdits, std::move(Run)});
}

FJson FAgentApi::Execute(const FJson& Request)
{
	FJson Response = FJson::object();
	const auto Fail = [&Response](std::string Error)
	{
		Response["Ok"] = false;
		Response["Error"] = std::move(Error);
		return Response;
	};
	if (!Request.is_object())
	{
		return Fail("A request must be a JSON object with a \"Command\"");
	}
	const auto Id = Request.find("Id");
	if (Id != Request.end())
	{
		Response["Id"] = *Id;
	}
	const auto CommandName = Request.find("Command");
	if (CommandName == Request.end() || !CommandName->is_string())
	{
		return Fail("A request needs a \"Command\" string; Help lists the commands");
	}
	const std::string& Name = CommandName->get_ref<const std::string&>();
	Response["Command"] = Name;
	const auto Command = std::find_if(
		Commands.begin(), Commands.end(), [&Name](const FCommand& Candidate) { return Candidate.Name == Name; });
	if (Command == Commands.end())
	{
		return Fail("Unknown command \"" + Name + "\"; Help lists the commands");
	}
	static const FJson NoArgs = FJson::object();
	const auto ArgsIt = Request.find("Args");
	const bool bHasArgs = ArgsIt != Request.end() && !ArgsIt->is_null();
	if (bHasArgs && !ArgsIt->is_object())
	{
		return Fail("\"Args\" must be an object");
	}

	FAgentCall Call{bHasArgs ? *ArgsIt : NoArgs};
	const auto Known = Command->Arguments.find("properties");
	for (const auto& [ArgName, Value] : Call.Args.items())
	{
		if (Known == Command->Arguments.end() || !Known->contains(ArgName))
		{
			Call.Warnings.push_back("Unknown argument \"" + ArgName + "\" was ignored");
		}
	}

	FEditorSession& Session = Editor.GetSession();
	// Whoever writes prefab files between two commands finds them in the scene with the next one.
	Session.RefreshPrefabs();
	// No frame comes between commands, and what is on a bone is where the last command's scene has the bone.
	Editor.UpdatePoses();
	bool bOk = false;
	if (Command->bEdits)
	{
		Session.BeginEditGroup(Name);
	}
	try
	{
		bOk = Command->Run(Call);
	}
	catch (const std::exception& Exception)
	{
		bOk = Call.Fail(std::string("Internal error: ") + Exception.what());
	}
	if (Command->bEdits)
	{
		Session.EndEditGroup();
	}

	Response["Ok"] = bOk;
	if (!bOk)
	{
		Response["Error"] = Call.Error;
	}
	if (bOk || !Call.Result.empty())
	{
		Response["Result"] = std::move(Call.Result);
	}
	if (!Call.Warnings.empty())
	{
		Response["Warnings"] = Call.Warnings;
	}
	return Response;
}

FJson FAgentApi::ExecuteAll(const FJson& Requests)
{
	FJson Responses = FJson::array();
	if (!Requests.is_array())
	{
		Responses.push_back(FJson{{"Ok", false}, {"Error", "A list of requests must be a JSON array"}});
		return Responses;
	}
	bool bFailed = false;
	for (const FJson& Request : Requests)
	{
		if (bFailed)
		{
			FJson Skipped{{"Ok", false}, {"Error", "Skipped after an earlier request failed"}};
			const auto Command = Request.is_object() ? Request.find("Command") : Request.end();
			if (Request.is_object() && Command != Request.end())
			{
				Skipped["Command"] = *Command;
			}
			Responses.push_back(std::move(Skipped));
			continue;
		}
		FJson Response = Execute(Request);
		bFailed = !Response["Ok"].get<bool>();
		Responses.push_back(std::move(Response));
	}
	return Responses;
}

void FAgentApi::Serve(std::istream& In, std::ostream& Out)
{
	std::string Line;
	while (std::getline(In, Line))
	{
		if (!Line.empty() && Line.back() == '\r')
		{
			Line.pop_back();
		}
		if (Line.find_first_not_of(" \t") == std::string::npos)
		{
			continue;
		}
		std::string Error;
		const std::optional<FJson> Request = ParseJson(Line, &Error);
		FJson Response;
		if (!Request)
		{
			Response = FJson{{"Ok", false}, {"Error", "The line is not JSON: " + Error}};
		}
		else
		{
			Response = Request->is_array() ? ExecuteAll(*Request) : Execute(*Request);
		}
		Out << WriteJson(Response, false) << '\n';
		Out.flush();
	}
}

bool FAgentApi::ReadEntity(FAgentCall& Call, const char* Name, FEntity& OutEntity, bool bAllowNone)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		OutEntity = NullEntity;
		return bAllowNone || Call.Fail(std::string("\"") + Name + "\" is required");
	}
	std::string Error;
	const std::optional<FEntity> Entity = FindEntity(Editor.GetSession().GetScene(), *Value, Error);
	if (!Entity)
	{
		return Call.Fail(std::string("\"") + Name + "\": " + Error);
	}
	OutEntity = *Entity;
	return true;
}

bool FAgentApi::ReadPlace(FAgentCall& Call, const char* Name, glm::vec3& OutPlace)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr || !Value->is_array())
	{
		FEntity Entity;
		if (!ReadEntity(Call, Name, Entity))
		{
			return false;
		}
		OutPlace = glm::vec3(Editor.GetSession().GetScene().GetWorldMatrix(Entity)[3]);
		return true;
	}
	if (Value->size() != 3 ||
		!std::all_of(Value->begin(), Value->end(), [](const FJson& Number) { return Number.is_number(); }))
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a place [x, y, z] or an entity");
	}
	for (glm::length_t Axis = 0; Axis < 3; ++Axis)
	{
		OutPlace[Axis] = (*Value)[static_cast<size_t>(Axis)].get<float>();
	}
	return true;
}

FJson FAgentApi::DescribeEntity(FEntity Entity)
{
	const FScene& Scene = Editor.GetSession().GetScene();
	const FEntity Parent = Scene.GetParent(Entity);
	FJson Children = FJson::array();
	for (FEntity Child : Scene.GetChildren(Entity))
	{
		Children.push_back(MakeEntityReference(Child));
	}
	const FSceneSerializer Serializer(Editor.GetTypes(), &Editor.GetAssets());
	FJson Description{
		{"Entity", MakeEntityReference(Entity)},
		{"Name", GetName(Scene, Entity)},
		{"Path", GetEntityPath(Scene, Entity)},
		{"Parent", Parent.IsNull() ? FJson(nullptr) : FJson(MakeEntityReference(Parent))},
		{"Children", std::move(Children)},
		{"Components",
		 Serializer.SaveComponents(
			 Scene, Entity, [](FEntity Target) { return FJson(MakeEntityReference(Target)); }, Editor.IsPlaying())}};
	if (const FEntity Instance = Editor.GetSession().GetPrefabInstance(Entity); !Instance.IsNull())
	{
		Description["Prefab"] = FJson{{"File", Editor.GetSession().GetPrefab(Entity)},
									  {"Instance", MakeEntityReference(Instance)},
									  {"Changes", Editor.GetSession().GetPrefabChanges(Entity)}};
	}
	return Description;
}

FJson FAgentApi::FormatClasses(const std::vector<FScriptEntry>& Entries, bool bNative) const
{
	FScene Scratch;
	const FEntity Entity = Scratch.CreateEntity("Scratch");
	if (bNative)
	{
		Scratch.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = Entries;
	}
	else
	{
		Scratch.GetRegistry().AddComponent<FScriptComponent>(Entity).Scripts = Entries;
	}
	const FSceneSerializer Serializer(Editor.GetTypes(), &Editor.GetAssets());
	FJson Components =
		Serializer.SaveComponents(Scratch, Entity, [](FEntity Target) { return FJson(MakeEntityReference(Target)); });
	return std::move(bNative ? Components["Actor"]["Classes"] : Components["Script"]["Scripts"]);
}

std::filesystem::path FAgentApi::ResolvePath(const std::string& Path) const
{
	const std::filesystem::path File = PathFromUtf8(Path);
	return File.is_absolute() ? File : Editor.GetAssets().GetProjectRoot() / File;
}

// ---- Commands: reading the scene ----

void FAgentApi::AddSceneCommands()
{
	Add("Help",
		"Lists the commands with their arguments (JSON schemas), and how entities and component values are written",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			FJson List = FJson::array();
			for (const FCommand& Command : Commands)
			{
				List.push_back(FJson{
					{"Name", Command.Name}, {"Description", Command.Description}, {"Arguments", Command.Arguments}});
			}
			Call.Result["Commands"] = std::move(List);
			Call.Result["EntityReferences"] =
				"\"#<index>.<generation>\" as responses give them (they change when undo, redo, opening a scene, "
				"stopping play or changing a prefab rebuilds the scene), or a path of names from a root such as "
				"\"Board/Row 2/Cell\" (the "
				"first entity of each name)";
			Call.Result["ComponentValues"] =
				"The scene file format: numbers, true/false, strings, [x, y, z] vectors, [x, y, z, w] rotations, enum "
				"names, asset paths (\"builtin:Cube\", or project relative), entity references or null; scripts as "
				"{ \"Scripts\": [ { \"Class\": ..., \"Fields\": { \"Speed\": { \"Type\": \"Float\", \"Value\": 2 } } } "
				"] }";
			return true;
		});

	Add("ListComponentTypes",
		"Every component type with its properties: name, type, description, asset type, enum values",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			FJson List = FJson::array();
			for (const std::unique_ptr<FComponentTypeInfo>& Type : Editor.GetTypes().GetComponentTypes())
			{
				FJson Properties = FJson::array();
				for (const FPropertyInfo& Info : Type->Properties)
				{
					FJson Entry{{"Name", Info.Name}, {"Type", LexToString(Info.Type)}};
					if (!Info.Description.empty())
					{
						Entry["Description"] = Info.Description;
					}
					if (Info.Type == EPropertyType::Asset)
					{
						Entry["AssetType"] = LexToString(Info.AssetType);
					}
					if (Info.Type == EPropertyType::Enum)
					{
						FJson Values = FJson::array();
						for (const FEnumEntry& Value : Info.Enum->Entries)
						{
							Values.push_back(Value.Name);
						}
						Entry["Values"] = std::move(Values);
					}
					if (Info.HasFlag(EPropertyFlags::Color))
					{
						Entry["Color"] = true;
					}
					if (Info.HasFlag(EPropertyFlags::Bits))
					{
						Entry["Bits"] = true;
					}
					if (Info.HasFlag(EPropertyFlags::Transient))
					{
						Entry["ReadOnly"] = true;
					}
					Properties.push_back(std::move(Entry));
				}
				List.push_back(FJson{
					{"Name", Type->Name}, {"Description", Type->Description}, {"Properties", std::move(Properties)}});
			}
			Call.Result["ComponentTypes"] = std::move(List);
			return true;
		});

	Add("GetScene",
		"The scene's file, state and entity tree (each entity's reference, name, component names and children, and the "
		"prefab that it is an instance of). While the game plays another scene than the edited one, its entities, and "
		"PlayingScene names it",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			const FEditorSession& Session = Editor.GetSession();
			const FScene& Scene = Session.GetScene();
			const FTypeRegistry& Types = Editor.GetTypes();
			const std::function<FJson(FEntity)> Describe = [&](FEntity Entity)
			{
				FJson Components = FJson::array();
				for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
				{
					if (Type->Has(Scene.GetRegistry(), Entity))
					{
						Components.push_back(Type->Name);
					}
				}
				FJson Node{{"Entity", MakeEntityReference(Entity)},
						   {"Name", GetName(Scene, Entity)},
						   {"Components", std::move(Components)}};
				if (Session.GetPrefabInstance(Entity) == Entity)
				{
					Node["Prefab"] = Session.GetPrefab(Entity);
				}
				const std::vector<FEntity>& Children = Scene.GetChildren(Entity);
				if (!Children.empty())
				{
					FJson ChildNodes = FJson::array();
					for (FEntity Child : Children)
					{
						ChildNodes.push_back(Describe(Child));
					}
					Node["Children"] = std::move(ChildNodes);
				}
				return Node;
			};
			FJson Roots = FJson::array();
			for (FEntity Root : Scene.GetRoots())
			{
				Roots.push_back(Describe(Root));
			}
			const FEntity Selection = Session.GetSelection();
			Call.Result["File"] =
				Session.GetScenePath().empty() ? FJson(nullptr) : FJson(PathToUtf8(Session.GetScenePath()));
			Call.Result["Modified"] = Session.IsModified();
			Call.Result["Playing"] = Editor.IsPlaying();
			AddPlayScene(Editor, Call.Result);
			Call.Result["Selection"] = Selection.IsNull() ? FJson(nullptr) : FJson(MakeEntityReference(Selection));
			FJson Selected = FJson::array();
			for (FEntity Entity : Session.GetSelectedEntities())
			{
				Selected.push_back(MakeEntityReference(Entity));
			}
			Call.Result["SelectedEntities"] = std::move(Selected);
			Call.Result["Entities"] = std::move(Roots);
			return true;
		});

	Add("GetEntity",
		"One entity: its reference, name, path, parent, children and every component with its property values. While "
		"playing, those include the read-only ones the game writes (such as a Joint's Position), and RunningClasses "
		"and RunningScripts have what its C++ objects and C# scripts hold now: each one's class and the current values "
		"of its fields (such as a score), in the format of the Actor and Script components",
		Arguments({{"Entity", EntityProperty("The entity")}}, {"Entity"}),
		false,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			Call.Result = DescribeEntity(Entity);
			const auto AddRunning = [&](const char* Key, IEditorScripting* Code, bool bNative)
			{
				const std::vector<FScriptEntry> Live =
					Code != nullptr ? Code->GetLiveScripts(Editor.GetSession().GetScene(), Entity)
									: std::vector<FScriptEntry>{};
				if (!Live.empty())
				{
					Call.Result[Key] = FormatClasses(Live, bNative);
				}
			};
			if (Editor.IsPlaying())
			{
				AddRunning("RunningClasses", &Editor.GetGameplay(), true);
				AddRunning("RunningScripts", Editor.GetScripting(), false);
			}
			return true;
		});

	Add("GetLog",
		"The editor's log lines from index Since on (pass the last response's Next to get only new lines)",
		Arguments({{"Since", Property("integer", "The first line to return; 0 (the default) for all")},
				   {"MaxVerbosity",
					Property("string",
							 "Only lines at least this severe: Fatal, Error, Warning, Log (the default) or Verbose")},
				   {"Category", Property("string", "Only lines of this category, such as Build, Script or Editor")}}),
		false,
		[this](FAgentCall& Call)
		{
			int64 Since = 0;
			std::string MaxVerbosity = "Log";
			std::string Category;
			if (!ReadInteger(Call, "Since", 0, std::numeric_limits<int64>::max(), Since) ||
				!ReadString(Call, "MaxVerbosity", MaxVerbosity, false) ||
				!ReadString(Call, "Category", Category, false))
			{
				return false;
			}
			const std::optional<ELogVerbosity> Verbosity = ParseVerbosity(MaxVerbosity);
			if (!Verbosity)
			{
				return Call.Fail("\"MaxVerbosity\" must be Fatal, Error, Warning, Log or Verbose");
			}
			size_t Next = 0;
			Call.Result["Lines"] = ReadLog(Editor.GetLog(),
										   static_cast<size_t>(Since),
										   *Verbosity,
										   Category.empty() ? nullptr : Category.c_str(),
										   Next);
			Call.Result["Next"] = Next;
			return true;
		});
}

// ---- Commands: editing ----

void FAgentApi::AddEditCommands()
{
	const auto ReadEntityValue = [this](FAgentCall& Call)
	{
		return [this, &Call](const FJson& Value) -> std::optional<FEntity>
		{
			std::string Error;
			std::optional<FEntity> Entity = FindEntity(Editor.GetSession().GetScene(), Value, Error);
			if (!Entity)
			{
				Call.Warnings.push_back(Error);
			}
			return Entity;
		};
	};

	Add("CreateEntity",
		"Creates an entity (under Parent, or at the root) with the given components, and selects it",
		Arguments({{"Name", Property("string", "Its name (default \"Entity\")")},
				   {"Parent", EntityProperty("The entity to create it under (default: none, at the root)")},
				   {"Components", ComponentsProperty("Its components (every entity has a Transform)")}}),
		true,
		[this, ReadEntityValue](FAgentCall& Call)
		{
			std::string Name = "Entity";
			FEntity Parent;
			if (!ReadString(Call, "Name", Name, false) || !ReadEntity(Call, "Parent", Parent, true))
			{
				return false;
			}
			FEditorSession& Session = Editor.GetSession();
			const FEntity Entity = Session.CreateEntity(Name, Parent);
			if (const FJson* Components = FindArgument(Call.Args, "Components"))
			{
				const FSceneSerializer Serializer(Editor.GetTypes(), &Editor.GetAssets());
				const std::vector<std::string> Warnings =
					Serializer.LoadComponents(Session.GetScene(), Entity, *Components, ReadEntityValue(Call), Name);
				Call.Warnings.insert(Call.Warnings.end(), Warnings.begin(), Warnings.end());
				Session.MarkModified("Set Components");
			}
			Call.Result["Entity"] = MakeEntityReference(Entity);
			Call.Result["Path"] = GetEntityPath(Session.GetScene(), Entity);
			return true;
		});

	Add("SetComponents",
		"Sets component property values on an entity, adding components it lacks; properties not given keep their "
		"values",
		Arguments({{"Entity", EntityProperty("The entity")}, {"Components", ComponentsProperty("The values to set")}},
				  {"Entity", "Components"}),
		true,
		[this, ReadEntityValue](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			const FJson* Components = FindArgument(Call.Args, "Components");
			if (Components == nullptr || !Components->is_object())
			{
				return Call.Fail("\"Components\" must be an object");
			}
			FEditorSession& Session = Editor.GetSession();
			const FSceneSerializer Serializer(Editor.GetTypes(), &Editor.GetAssets());
			const std::vector<std::string> Warnings =
				Serializer.LoadComponents(Session.GetScene(),
										  Entity,
										  *Components,
										  ReadEntityValue(Call),
										  GetEntityPath(Session.GetScene(), Entity));
			Call.Warnings.insert(Call.Warnings.end(), Warnings.begin(), Warnings.end());
			Session.MarkModified("Set Components");
			Call.Result["Entity"] = MakeEntityReference(Entity);
			return true;
		});

	Add("RemoveComponent",
		"Removes a component from an entity (every entity keeps its Transform)",
		Arguments({{"Entity", EntityProperty("The entity")}, {"Component", Property("string", "The component type")}},
				  {"Entity", "Component"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			std::string Component;
			if (!ReadEntity(Call, "Entity", Entity) || !ReadString(Call, "Component", Component, true))
			{
				return false;
			}
			const FComponentTypeInfo* Type = Editor.GetTypes().FindComponentType(Component);
			if (Type == nullptr)
			{
				return Call.Fail("No component type is called \"" + Component + "\"; ListComponentTypes lists them");
			}
			if (Type->ComponentTypeId == GetComponentTypeId<FTransformComponent>())
			{
				return Call.Fail("Every entity keeps its Transform");
			}
			if (!Type->Has(Editor.GetSession().GetScene().GetRegistry(), Entity))
			{
				Call.Warnings.push_back("The entity had no " + Component);
			}
			Editor.GetSession().RemoveComponent(Entity, *Type);
			return true;
		});

	Add("DestroyEntity",
		"Destroys an entity and its descendants",
		Arguments({{"Entity", EntityProperty("The entity")}}, {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			Editor.GetSession().DestroyEntity(Entity);
			return true;
		});

	Add("RenameEntity",
		"Renames an entity",
		Arguments({{"Entity", EntityProperty("The entity")}, {"Name", Property("string", "The new name")}},
				  {"Entity", "Name"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			std::string Name;
			if (!ReadEntity(Call, "Entity", Entity) || !ReadString(Call, "Name", Name, true))
			{
				return false;
			}
			Editor.GetSession().RenameEntity(Entity, Name);
			Call.Result["Path"] = GetEntityPath(Editor.GetSession().GetScene(), Entity);
			return true;
		});

	Add("SetParent",
		"Moves an entity under another, keeping its local transform (Parent null or left out: to the root)",
		Arguments({{"Entity", EntityProperty("The entity")}, {"Parent", EntityProperty("The new parent, or null")}},
				  {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			FEntity Parent;
			if (!ReadEntity(Call, "Entity", Entity) || !ReadEntity(Call, "Parent", Parent, true))
			{
				return false;
			}
			if (!Editor.GetSession().SetParent(Entity, Parent))
			{
				return Call.Fail("An entity cannot be moved under itself or its own descendant");
			}
			Call.Result["Path"] = GetEntityPath(Editor.GetSession().GetScene(), Entity);
			return true;
		});

	Add("DuplicateEntity",
		"Copies an entity with its descendants next to it, and selects the copy",
		Arguments({{"Entity", EntityProperty("The entity")}}, {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			const FEntity Copy = Editor.GetSession().DuplicateEntity(Entity);
			Call.Result["Entity"] = MakeEntityReference(Copy);
			Call.Result["Path"] = GetEntityPath(Editor.GetSession().GetScene(), Copy);
			return true;
		});

	Add("InstantiatePrefab",
		"Adds an instance of a prefab file under Parent, or at the root, and selects it. It is linked: the scene saves "
		"what it changes only, and changes of the file reach it (see ApplyPrefab). Scene files add copies of their "
		"entities; a model file (.fbx, .obj) in the project adds an entity per node, with its parts' meshes and "
		"materials, or for one with bones or animations an entity per part below one with an AnimationPlayer",
		Arguments({{"Path", Property("string", "The file, relative to the project folder or absolute")},
				   {"Parent", EntityProperty("The entity to add it under (default: none, at the root)")},
				   {"Linked", Property("boolean", "False for a copy without a link to the prefab (default: true)")}},
				  {"Path"}),
		true,
		[this](FAgentCall& Call)
		{
			std::string Path;
			FEntity Parent;
			bool bLinked = true;
			if (!ReadString(Call, "Path", Path, true) || !ReadEntity(Call, "Parent", Parent, true) ||
				!ReadBool(Call, "Linked", bLinked))
			{
				return false;
			}
			std::string Error;
			std::vector<std::string> Warnings;
			const FEntity Root = Editor.GetSession().InstantiateFile(
				Editor.GetAssets().GetProjectRoot(), ResolvePath(Path), Parent, Error, Warnings);
			Call.Warnings.insert(Call.Warnings.end(), Warnings.begin(), Warnings.end());
			if (!Error.empty())
			{
				return Call.Fail("Cannot instantiate \"" + Path + "\": " + Error);
			}
			if (!bLinked)
			{
				Editor.GetSession().BreakPrefabLink(Root);
			}
			Call.Result["Entity"] = Root.IsNull() ? FJson(nullptr) : FJson(MakeEntityReference(Root));
			return true;
		});

	Add("SavePrefab",
		"Saves an entity with those below it as a prefab file (folders are created), for InstantiatePrefab, "
		"SpawnPrefab in C++ and Scene.Instantiate in C#. The prefab stands at the origin, and the entity becomes its "
		"first instance, in the same place",
		Arguments({{"Entity", EntityProperty("The entity to save")},
				   {"Path",
					Property("string",
							 "Where to save, relative to the project folder or absolute, such as "
							 "\"Prefabs/Explosion.prefab.json\"")}},
				  {"Entity", "Path"}),
		true,
		[this](FAgentCall& Call)
		{
			std::string Path;
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity) || !ReadString(Call, "Path", Path, true))
			{
				return false;
			}
			const std::filesystem::path File = ResolvePath(Path);
			std::string Error;
			if (!Editor.GetSession().SavePrefab(Entity, File, Error, &Entity))
			{
				return Call.Fail("Cannot save \"" + PathToUtf8(File) + "\": " + Error);
			}
			Editor.GetContentBrowser().Refresh();
			Call.Result["File"] = PathToUtf8(File);
			Call.Result["Entity"] = MakeEntityReference(Entity);
			return true;
		});

	Add("ApplyPrefab",
		"Writes what an instance of a prefab changes (GetEntity's Prefab), and what was added below it, to the "
		"prefab's file, and so to all its other instances, except where those have changes of their own. Entity "
		"references are new ones afterwards",
		Arguments({{"Entity", EntityProperty("The instance, or a part of it")}}, {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			std::string Error;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			if (!Editor.GetSession().ApplyPrefab(Entity, Error, &Entity))
			{
				return Call.Fail("Cannot apply it to its prefab: " + Error);
			}
			Editor.GetContentBrowser().Refresh();
			Call.Result["Entity"] = MakeEntityReference(Entity);
			Call.Result["Prefab"] = Editor.GetSession().GetPrefab(Entity);
			return true;
		});

	Add("RevertPrefab",
		"Makes an instance of a prefab as the prefab is, where it stands: its changes go, and what was added below it. "
		"Entity references are new ones afterwards. With a Component, only that one of the Entity gets the prefab's "
		"values again, or with a Property too, only that property",
		Arguments({{"Entity", EntityProperty("The instance, or a part of it")},
				   {"Component", Property("string", "A component type, to revert no more than that one of the entity")},
				   {"Property", Property("string", "A property of the component, to revert no more than that")}},
				  {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			std::string Component;
			std::string PropertyName;
			if (!ReadEntity(Call, "Entity", Entity) || !ReadString(Call, "Component", Component, false) ||
				!ReadString(Call, "Property", PropertyName, false))
			{
				return false;
			}
			if (Component.empty() && !PropertyName.empty())
			{
				return Call.Fail("\"Property\" needs a \"Component\"");
			}
			FEditorSession& Session = Editor.GetSession();
			if (Session.GetPrefabInstance(Entity).IsNull())
			{
				return Call.Fail("It is no instance of a prefab");
			}
			if (Component.empty() ? !Session.RevertPrefab(Entity, &Entity)
								  : !Session.RevertToPrefab(Entity, Component, PropertyName))
			{
				return Call.Fail(Component.empty() ? "The prefab cannot be read"
												   : "There is no such component or property in the prefab");
			}
			Call.Result["Entity"] = MakeEntityReference(Entity);
			return true;
		});

	Add("BreakPrefabLink",
		"Makes an instance of a prefab plain entities, as they are: changes of the prefab do not reach them any more",
		Arguments({{"Entity", EntityProperty("The instance, or a part of it")}}, {"Entity"}),
		true,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity))
			{
				return false;
			}
			return Editor.GetSession().BreakPrefabLink(Entity) || Call.Fail("It is no instance of a prefab");
		});

	Add("DescribeModel",
		"Lists what is in a model file (.fbx, .obj) of the project, without adding anything to the scene: its meshes, "
		"the "
		"textures inside it and its animations, as the references that component properties take, and its bones, for "
		"BoneAttachment",
		Arguments({{"Path", Property("string", "The file, relative to the project folder")}}, {"Path"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Path;
			if (!ReadString(Call, "Path", Path, true))
			{
				return false;
			}
			const std::optional<std::string> Reference = FAssetManager::NormalizeReference(Path);
			if (!Reference || !IsModelFileName(*Reference))
			{
				return Call.Fail("\"" + Path + "\" is not the path of a model file inside the project");
			}
			std::ifstream Stream(ResolvePath(*Reference), std::ios::binary);
			const std::vector<uint8> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
			const FModelImportResult Import = ImportModelFromMemory(Bytes.data(), Bytes.size(), *Reference);
			const FAnimationImportResult Animations =
				ImportAnimationsFromMemory(Bytes.data(), Bytes.size(), *Reference);
			// A file may have only bones and animations, and one without them is told by the first.
			if (!Import.Model && !Animations.Data)
			{
				return Call.Fail("Cannot read \"" + Path + "\": " + Import.Error);
			}
			const std::vector<std::string>& Warnings = Import.Model ? Import.Warnings : Animations.Warnings;
			Call.Warnings.insert(Call.Warnings.end(), Warnings.begin(), Warnings.end());
			FJson Meshes = FJson::array();
			FJson Textures = FJson::array();
			if (Import.Model)
			{
				for (const FModelPart& Part : Import.Model->Parts)
				{
					Meshes.push_back({{"Mesh", *Reference + "#" + Part.Name}, {"Skinned", Part.Mesh.IsSkinned()}});
				}
				for (const FModelTexture& Texture : Import.Model->Textures)
				{
					Textures.push_back(*Reference + "#" + Texture.Name);
				}
			}
			FJson Clips = FJson::array();
			FJson Bones = FJson::array();
			FAnimationEvents Events = LoadAnimationEvents(ResolvePath(*Reference)).value_or(FAnimationEvents());
			if (Animations.Data)
			{
				for (const FAnimationClip& Clip : Animations.Data->Animations)
				{
					FJson Described{{"Animation", *Reference + "#" + Clip.Name}, {"Seconds", Clip.Duration}};
					for (const FAnimationEvent& Event : Events[Clip.Name])
					{
						Described["Events"].push_back({{"Time", Event.Time}, {"Name", Event.Name}});
					}
					Clips.push_back(std::move(Described));
				}
				for (const FSkeletonBone& Bone : Animations.Data->Skeleton.GetBones())
				{
					Bones.push_back(Bone.Name);
				}
			}
			Call.Result = FJson{{"Meshes", std::move(Meshes)},
								{"Textures", std::move(Textures)},
								{"Animations", std::move(Clips)},
								{"Bones", std::move(Bones)}};
			return true;
		});

	Add("SetAnimationEvents",
		"Sets the events of an animation, in place of those it has: the game's code hears of each when the animation "
		"comes to its time (NotifyAnimationEvent in C++, OnAnimationEvent in C#), for footsteps, hits and the like. "
		"They "
		"are saved beside the model file",
		Arguments({{"Animation", Property("string", "The animation, such as \"Models/Hero.fbx#Walk\" (DescribeModel)")},
				   {"Events",
					FJson{{"type", "array"},
						  {"description", "Each with a Time, in seconds from the animation's beginning, and a Name"},
						  {"items",
						   {{"type", "object"},
							{"properties", {{"Time", {{"type", "number"}}}, {"Name", {{"type", "string"}}}}},
							{"required", FJson::array({"Time", "Name"})}}}}}},
				  {"Animation", "Events"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Reference;
			if (!ReadString(Call, "Animation", Reference, true))
			{
				return false;
			}
			const auto List = Call.Args.find("Events");
			if (List == Call.Args.end() || !List->is_array())
			{
				return Call.Fail("\"Events\" must be a list of events");
			}
			std::vector<FAnimationEvent> Events;
			for (const FJson& Json : *List)
			{
				FAnimationEvent Event;
				std::string Error;
				if (!ReadAnimationEvent(Json, Event, Error))
				{
					return Call.Fail("\"Events\": " + Error);
				}
				Events.push_back(std::move(Event));
			}
			const FAnimationId Id = Editor.GetAssets().Load(EAssetType::Animation, Reference);
			const FAnimationClip* const Clip = Editor.GetAnimations().FindAnimation(Id);
			if (Clip == nullptr)
			{
				return Call.Fail("There is no animation \"" + Reference + "\"");
			}
			for (const FAnimationEvent& Event : Events)
			{
				if (Event.Time > Clip->Duration)
				{
					Call.Warnings.push_back("\"" + Event.Name + "\" is after the animation's end, and comes there");
				}
			}
			std::string Error;
			return SaveAnimationEventsOf(Editor.GetAssets(), Editor.GetAnimations(), Id, Events, Error) ||
				   Call.Fail(Error);
		});

	Add("Select",
		"Selects an entity (null: none), as clicking it would, or several",
		Arguments(
			{{"Entity", EntityProperty("The entity, or null")},
			 {"Entities",
			  FJson{{"type", "array"},
					{"items", {{"type", "string"}}},
					{"description",
					 "Several entities in place of Entity, each as Entity takes one. The last is the one that the "
					 "gizmo is at"}}}}),
		false,
		[this](FAgentCall& Call)
		{
			FEntity Entity;
			if (!ReadEntity(Call, "Entity", Entity, true))
			{
				return false;
			}
			std::vector<FEntity> Selected;
			if (const FJson* List = FindArgument(Call.Args, "Entities"))
			{
				if (!List->is_array() || !Entity.IsNull())
				{
					return Call.Fail("\"Entities\" must be a list of entities, without \"Entity\"");
				}
				for (const FJson& Reference : *List)
				{
					std::string Error;
					const std::optional<FEntity> Found = FindEntity(Editor.GetSession().GetScene(), Reference, Error);
					if (!Found)
					{
						return Call.Fail("\"Entities\": " + Error);
					}
					Selected.push_back(*Found);
				}
			}
			else if (!Entity.IsNull())
			{
				Selected.push_back(Entity);
			}
			Editor.GetSession().SetSelection(Selected);
			return true;
		});

	Add("Undo",
		"Undoes the last edit (each editing command is one)",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			FEditorSession& Session = Editor.GetSession();
			const std::string Description = Session.GetUndoDescription();
			if (!Session.CanUndo() || !Session.Undo())
			{
				return Call.Fail(Editor.IsPlaying() ? "Nothing can be undone while playing"
													: "There is nothing to undo");
			}
			Call.Result["Undone"] = Description;
			return true;
		});

	Add("Redo",
		"Applies the last undone edit again",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			FEditorSession& Session = Editor.GetSession();
			const std::string Description = Session.GetRedoDescription();
			if (!Session.CanRedo() || !Session.Redo())
			{
				return Call.Fail("There is nothing to redo");
			}
			Call.Result["Redone"] = Description;
			return true;
		});
}

// ---- Commands: landscapes ----

void FAgentApi::AddLandscapeCommands()
{
	const char* const WhichGround = "The entity with the landscape (default: the selected one, or the scene's first)";

	// The entity of a command and its ground, or null with the call's error set.
	const auto FindGroundOf = [this](FAgentCall& Call, FEntity& OutEntity) -> std::shared_ptr<const FLandscape>
	{
		if (!ReadEntity(Call, "Entity", OutEntity, true))
		{
			return nullptr;
		}
		const FEditorSession& Session = Editor.GetSession();
		const bool bGiven = !OutEntity.IsNull();
		OutEntity = bGiven ? OutEntity : FindLandscapeEntity(Session);
		std::shared_ptr<const FLandscape> Ground = GetLandscapeOf(Session, OutEntity);
		if (Ground == nullptr)
		{
			Call.Fail(bGiven ? "The entity has no Landscape with ground"
							 : "The scene has no landscape: make one with CreateLandscape");
		}
		return Ground;
	};

	Add("CreateLandscape",
		"Makes ground with hills and valleys, solid, with a file of its own in the project's folder Landscapes: flat "
		"at the height of its Position, or with the heights of a picture. EditLandscape changes it, and its Landscape "
		"component has the colours and textures of its four layers",
		Arguments(
			{{"Name", Property("string", "The name of the entity and the file (default \"Landscape\")")},
			 {"Position", PlaceProperty("Where its middle is (default: the middle of the world)")},
			 {"TilesX", Property("integer", "Tiles of 64 x 64 squares along X, from 1 to 32 (default 8)")},
			 {"TilesZ", Property("integer", "The same along Z (default 8)")},
			 {"Spacing", Property("number", "The size of a square in metres, from 0.1 to 100 (default 1)")},
			 {"Heightmap",
			  Property("string",
					   "A picture whose brightness is the height, stretched over all of it, its top towards -Z: a "
					   "PNG with 8 or 16 bits, or an .r16 file. Relative to the project folder or absolute")},
			 {"MinHeight", Property("number", "The height of the picture's black in metres (default 0)")},
			 {"MaxHeight", Property("number", "The height of its white (default 100)")}}),
		true,
		[this](FAgentCall& Call)
		{
			constexpr double Highest = 10000.0;
			std::string Name = "Landscape";
			std::string Heightmap;
			glm::vec3 Position(0.0f);
			int64 TilesX = 8;
			int64 TilesZ = 8;
			double Spacing = 1.0;
			double MinHeight = 0.0;
			double MaxHeight = 100.0;
			if (!ReadString(Call, "Name", Name, false) ||
				(FindArgument(Call.Args, "Position") != nullptr && !ReadPlace(Call, "Position", Position)) ||
				!ReadInteger(Call, "TilesX", 1, MaxLandscapeTiles, TilesX) ||
				!ReadInteger(Call, "TilesZ", 1, MaxLandscapeTiles, TilesZ) ||
				!ReadNumber(Call, "Spacing", 0.1, 100.0, Spacing) || !ReadString(Call, "Heightmap", Heightmap, false) ||
				!ReadNumber(Call, "MinHeight", -Highest, Highest, MinHeight) ||
				!ReadNumber(Call, "MaxHeight", -Highest, Highest, MaxHeight))
			{
				return false;
			}
			std::string Error;
			std::shared_ptr<const FLandscape> Ground = FLandscape::MakeFlat(
				{static_cast<uint32>(TilesX), static_cast<uint32>(TilesZ), static_cast<float>(Spacing)});
			if (!Heightmap.empty())
			{
				Ground = ReadHeightmap(*Ground,
									   ResolvePath(Heightmap),
									   static_cast<float>(MinHeight),
									   static_cast<float>(MaxHeight),
									   Error);
				if (Ground == nullptr)
				{
					return Call.Fail("\"Heightmap\": " + Error);
				}
			}
			FEditorSession& Session = Editor.GetSession();
			const FEntity Entity = CreateLandscape(Session, Editor.GetAssets(), Name, Ground, Position, Error);
			if (Entity.IsNull())
			{
				return Call.Fail(Error);
			}
			Editor.GetContentBrowser().Refresh();
			Call.Result["Entity"] = MakeEntityReference(Entity);
			Call.Result["Path"] = GetEntityPath(Session.GetScene(), Entity);
			Call.Result["File"] = Editor.GetAssets().GetAssetPath(
				EAssetType::Landscape,
				Session.GetScene().GetRegistry().GetComponent<FLandscapeComponent>(Entity).LandscapeId);
			DescribeGround(*Ground, Session.GetScene().GetWorldMatrix(Entity), Call.Result);
			return true;
		});

	Add("EditLandscape",
		"Changes the ground of a landscape with brushes, one stroke after the other, as one undo step. Each stroke has "
		"a Tool: Raise and Lower by Amount metres, Smooth, Flatten to a Height (along a Way with an EndHeight too, for "
		"roads and ramps), Noise for hills, or Paint for what the ground is made of. Saving the scene writes the "
		"landscape's file",
		Arguments(
			{{"Entity", EntityProperty(WhichGround)},
			 {"Strokes",
			  FJson{
				  {"type", "array"},
				  {"description", "The strokes, in order"},
				  {"items",
				   {{"type", "object"},
					{"properties",
					 {{"Tool",
					   {{"type", "string"}, {"enum", {"Raise", "Lower", "Smooth", "Flatten", "Noise", "Paint"}}}},
					  {"Way",
					   {{"type", "array"},
						{"items", {{"type", "array"}, {"items", {{"type", "number"}}}}},
						{"description",
						 "Places in the world along X and Z, [[x, z], ...]: one to work around it, or several to work "
						 "along the lines between them. Without it, all of the ground"}}},
					  {"Radius", Property("number", "How far from the way the brush reaches, in metres (default 10)")},
					  {"Falloff",
					   Property("number",
								"The part of the radius over which it gets weaker, from 0 for an edge to 1 (default "
								"0.5)")},
					  {"Amount",
					   Property("number",
								"Raise, Lower and Noise: metres. The others: how much of the way to the goal, from 0 "
								"to 1 (default 1)")},
					  {"Height",
					   Property("number",
								"Flatten: the height in the world (default: that of the ground where the way "
								"begins)")},
					  {"EndHeight",
					   Property("number", "Flatten: the height at the way's end, to which it goes evenly")},
					  {"NoiseSize", Property("number", "Noise: how wide the hills are, in metres (default 20)")},
					  {"Seed", Property("integer", "Noise: another number makes other hills (default 0)")},
					  {"Layer", Property("integer", "Paint: the layer, from 1 to 4")},
					  {"MinSlope",
					   Property("number",
								"Paint: only where the ground is at least as steep, in degrees (default 0), such as "
								"35 for rock")},
					  {"MaxSlope", Property("number", "Paint: only where it is not steeper (default 90)")}}},
					{"required", FJson::array({"Tool"})}}}}}},
			{"Strokes"}),
		true,
		[this, FindGroundOf](FAgentCall& Call)
		{
			FEntity Entity;
			std::shared_ptr<const FLandscape> Ground = FindGroundOf(Call, Entity);
			if (Ground == nullptr)
			{
				return false;
			}
			const FJson* const List = FindArgument(Call.Args, "Strokes");
			if (List == nullptr || !List->is_array() || List->empty())
			{
				return Call.Fail("\"Strokes\" must be a list of strokes, each an object with a \"Tool\"");
			}
			FEditorSession& Session = Editor.GetSession();
			const glm::mat4 World = Session.GetScene().GetWorldMatrix(Entity);
			const std::shared_ptr<const FLandscape> Before = Ground;
			for (size_t Index = 0; Index < List->size(); ++Index)
			{
				const std::string Which = "Stroke " + std::to_string(Index + 1);
				FAgentCall Given((*List)[Index]);
				FLandscapeStroke Stroke;
				if (!Given.Args.is_object() || !ReadLandscapeStroke(Given, Stroke))
				{
					return Call.Fail(Which + ": " + (Given.Error.empty() ? "it must be an object" : Given.Error));
				}
				if (Stroke.bOwnHeight)
				{
					const std::optional<glm::vec3> Start = FindGround(*Ground, World, Stroke.Way.front());
					if (!Start)
					{
						return Call.Fail(Which + ": its way begins beside the ground, so it needs a \"Height\"");
					}
					Stroke.Brush.Height = Start->y;
				}
				std::vector<glm::vec2> Way;
				for (const glm::vec2& Place : Stroke.Way)
				{
					Way.push_back(ToLandscapeSpace(World, Place));
				}
				if (Way.empty())
				{
					Way.emplace_back(0.0f);
				}
				if (std::shared_ptr<const FLandscape> Changed =
						ApplyLandscapeBrush(*Ground, ToLandscapeSpace(World, Stroke.Brush), Way))
				{
					Ground = std::move(Changed);
				}
				else
				{
					Call.Warnings.push_back(Which + " changed nothing");
				}
			}
			std::string Error;
			if (Ground != Before &&
				!ChangeLandscapeOf(Session, Editor.GetAssets(), Entity, Ground, "Edit Landscape", Error))
			{
				return Call.Fail(Error);
			}
			Call.Result["Entity"] = MakeEntityReference(Entity);
			DescribeGround(*Ground, World, Call.Result);
			return true;
		});

	Add("DescribeLandscape",
		"How large a landscape is and its lowest and highest places, and for Places the ground there: its Height in "
		"the world, how steep it is (Slope, in degrees) and how much there is of each of its Layers, or null beside it",
		Arguments({{"Entity", EntityProperty(WhichGround)},
				   {"Places",
					FJson{{"type", "array"},
						  {"items", {{"type", "array"}, {"items", {{"type", "number"}}}}},
						  {"description", "Places in the world along X and Z: [[x, z], ...]"}}}}),
		false,
		[this, FindGroundOf](FAgentCall& Call)
		{
			FEntity Entity;
			const std::shared_ptr<const FLandscape> Ground = FindGroundOf(Call, Entity);
			if (Ground == nullptr)
			{
				return false;
			}
			const FScene& Scene = Editor.GetSession().GetScene();
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			FJson Places = FJson::array();
			if (FindArgument(Call.Args, "Places") != nullptr)
			{
				const std::optional<std::vector<glm::vec2>> Given = ReadPlacesAlongGround(Call, "Places");
				if (!Given)
				{
					return false;
				}
				for (const glm::vec2& Place : *Given)
				{
					const std::optional<glm::vec3> Found = FindGround(*Ground, World, Place);
					if (!Found)
					{
						Places.push_back(nullptr);
						continue;
					}
					const glm::ivec2 Sample(glm::round(Ground->GetSampleAt(ToLandscapeSpace(World, Place))));
					const glm::vec3 Normal = glm::normalize(glm::transpose(glm::inverse(glm::mat3(World))) *
															Ground->GetNormalAt(Sample.x, Sample.y));
					const glm::vec4 Layers = glm::vec4(Ground->GetLayersAt(Sample.x, Sample.y)) / 255.0f;
					Places.push_back(FJson{
						{"Height", Found->y},
						{"Slope", glm::degrees(std::acos(glm::clamp(Normal.y, -1.0f, 1.0f)))},
						{"Layers", FJson::array({Layers.x, Layers.y, Layers.z, Layers.w})},
					});
				}
			}
			Call.Result["Entity"] = MakeEntityReference(Entity);
			Call.Result["File"] = Editor.GetAssets().GetAssetPath(
				EAssetType::Landscape, Scene.GetRegistry().GetComponent<FLandscapeComponent>(Entity).LandscapeId);
			DescribeGround(*Ground, World, Call.Result);
			if (!Places.empty())
			{
				Call.Result["Places"] = std::move(Places);
			}
			return true;
		});
}

// ---- Commands: files, play mode and screenshots ----

void FAgentApi::AddFileAndPlayCommands()
{
	const auto CheckDiscard = [this](FAgentCall& Call)
	{
		bool bDiscard = false;
		if (!ReadBool(Call, "Discard", bDiscard))
		{
			return false;
		}
		if (Editor.IsPlaying())
		{
			return Call.Fail("Stop playing first");
		}
		if (Editor.GetSession().IsModified() && !bDiscard)
		{
			return Call.Fail("The scene has unsaved changes: save it first, or pass \"Discard\": true");
		}
		return true;
	};
	const FJson DiscardProperty = Property("boolean", "Lose unsaved changes (otherwise they stop the command)");

	Add("NewScene",
		"Replaces the scene with an empty one that has no file",
		Arguments({{"Discard", DiscardProperty}}),
		false,
		[this, CheckDiscard](FAgentCall& Call)
		{
			if (!CheckDiscard(Call))
			{
				return false;
			}
			Editor.GetSession().NewScene();
			return true;
		});

	Add("OpenScene",
		"Opens a scene file",
		Arguments({{"Path", Property("string", "The file, relative to the project folder or absolute")},
				   {"Discard", DiscardProperty}},
				  {"Path"}),
		false,
		[this, CheckDiscard](FAgentCall& Call)
		{
			std::string Path;
			if (!ReadString(Call, "Path", Path, true) || !CheckDiscard(Call))
			{
				return false;
			}
			std::string Error;
			std::vector<std::string> Warnings;
			const bool bOpened = Editor.GetSession().OpenScene(ResolvePath(Path), Error, Warnings);
			Call.Warnings.insert(Call.Warnings.end(), Warnings.begin(), Warnings.end());
			if (!bOpened)
			{
				return Call.Fail("Cannot open \"" + Path + "\": " + Error);
			}
			Call.Result["File"] = PathToUtf8(Editor.GetSession().GetScenePath());
			return true;
		});

	Add("SaveScene",
		"Saves the scene to its file, or to Path (folders are created), which becomes its file",
		Arguments({{"Path", Property("string", "Where to save, relative to the project folder or absolute")}}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Path;
			if (!ReadString(Call, "Path", Path, false))
			{
				return false;
			}
			if (Editor.IsPlaying())
			{
				return Call.Fail("Stop playing first: the scene being played is not the one being edited");
			}
			FEditorSession& Session = Editor.GetSession();
			if (Path.empty() && Session.GetScenePath().empty())
			{
				return Call.Fail("The scene has no file yet: give a \"Path\"");
			}
			const std::filesystem::path File = Path.empty() ? Session.GetScenePath() : ResolvePath(Path);
			std::error_code Error;
			if (File.has_parent_path())
			{
				std::filesystem::create_directories(File.parent_path(), Error);
			}
			if (!Session.SaveSceneAs(File))
			{
				return Call.Fail("Cannot write \"" + PathToUtf8(File) + "\"");
			}
			Editor.GetContentBrowser().Refresh();
			Call.Result["File"] = PathToUtf8(File);
			return true;
		});

	Add("Play",
		"Starts play mode: the scene's systems (physics, audio, the game's code) run as the game would; Stop restores "
		"the "
		"scene",
		Arguments(),
		false,
		[this](FAgentCall& Call) { return Editor.Play() || Call.Fail("Already playing"); });

	Add("Stop",
		"Stops play mode and brings the scene back as it was when Play started",
		Arguments(),
		false,
		[this](FAgentCall& Call) { return Editor.Stop() || Call.Fail("Not playing"); });

	Add("Step",
		"While playing: runs the game for Frames frames of DeltaSeconds each (fixed updates at 60 per second). If the "
		"game quits, play stops there and the result has Quit set; while the game has paused itself, GamePaused; and "
		"while it plays another scene than the edited one, PlayingScene, whose entities all commands then show",
		Arguments({{"Frames", Property("integer", "How many frames (default 1)")},
				   {"DeltaSeconds", Property("number", "The length of a frame (default 1/60)")}}),
		false,
		[this](FAgentCall& Call)
		{
			int64 Frames = 1;
			double DeltaSeconds = FEditor::PlayFixedDeltaSeconds;
			if (!ReadInteger(Call, "Frames", 1, 100000, Frames) ||
				!ReadNumber(Call, "DeltaSeconds", 1e-4, 1.0, DeltaSeconds))
			{
				return false;
			}
			if (!Editor.RunPlayFrames(static_cast<uint32>(Frames), DeltaSeconds))
			{
				return Call.Fail("Not playing: Play first");
			}
			if (!Editor.IsPlaying())
			{
				Call.Result["Quit"] = true;
				Call.Warnings.push_back(
					"The game quit (Application.Quit): play stopped and the scene is back as it was");
				return true;
			}
			Call.Result["Frame"] = Editor.GetPlayFrameCount();
			AddPlayScene(Editor, Call.Result);
			if (Editor.IsGamePaused())
			{
				Call.Result["GamePaused"] = true;
			}
			return true;
		});

	Add("SetInput",
		"Sets the keyboard, mouse and gamepad the game reads from the next Step on: the keys and buttons listed are "
		"held, all others are released. A key that goes down reads as pressed in one frame, then as held",
		Arguments(
			{{"Keys",
			  FJson{
				  {"type", "array"},
				  {"items", {{"type", "string"}}},
				  {"description",
				   "The keys to hold, named as the C# Key enum names them: A to Z, Num0 to Num9, F1 to F12, Space, "
				   "Escape, Enter, Tab, Backspace, Delete, Left, Right, Up, Down, LeftShift, RightShift, LeftControl, "
				   "RightControl, LeftAlt, RightAlt"}}},
			 {"MouseButtons",
			  FJson{{"type", "array"},
					{"items", {{"type", "string"}}},
					{"description", "The mouse buttons to hold: Left, Right, Middle"}}},
			 {"MousePosition",
			  FJson{{"type", "array"},
					{"items", {{"type", "number"}}},
					{"description",
					 "The cursor position [x, y] in pixels from the top left of the screen (default: unchanged)"}}},
			 {"GamepadButtons",
			  FJson{
				  {"type", "array"},
				  {"items", {{"type", "string"}}},
				  {"description",
				   "The gamepad buttons to hold, named as the C# GamepadButton enum names them: FaceBottom (A or "
				   "cross), "
				   "FaceRight, FaceLeft, FaceTop, LeftShoulder, RightShoulder, LeftTrigger, RightTrigger, SpecialLeft, "
				   "SpecialRight (Menu or Options), LeftThumbstick, RightThumbstick, DPadUp, DPadDown, DPadLeft, "
				   "DPadRight. A gamepad is connected once anything on it was used"}}},
			 {"GamepadAxes",
			  FJson{
				  {"type", "object"},
				  {"additionalProperties", {{"type", "number"}}},
				  {"description",
				   "Where its sticks and triggers are held, 0 for those left out: LeftX, LeftY, RightX and RightY from "
				   "-1 to 1, right and up being positive, LeftTrigger and RightTrigger from 0 to 1"}}},
			 {"MouseOver",
			  EntityProperty("Instead of MousePosition: a widget, such as a button, whose middle the cursor goes to")},
			 {"ScreenSize",
			  FJson{{"type", "array"},
					{"items", {{"type", "number"}}},
					{"description",
					 "The size [width, height] of the screen the cursor is on, whose shape the user interface is laid "
					 "out for (800 x 450 at first, as Screenshot's)"}}}}),
		false,
		[this](FAgentCall& Call)
		{
			const auto ReadNames = [&Call](const char* Name, auto& OutHeld) -> bool
			{
				const FJson* Value = FindArgument(Call.Args, Name);
				if (Value == nullptr)
				{
					return true;
				}
				if (!Value->is_array())
				{
					return Call.Fail(std::string("\"") + Name + "\" must be an array of names");
				}
				for (const FJson& Item : *Value)
				{
					typename std::decay_t<decltype(OutHeld)>::value_type Parsed{};
					if (!Item.is_string() || !LexFromString(Item.get_ref<const std::string&>(), Parsed))
					{
						return Call.Fail(std::string("\"") + Name + "\": " + WriteJson(Item, false) +
										 " is not one of the names the description lists");
					}
					OutHeld.push_back(Parsed);
				}
				return true;
			};
			std::vector<EKey> Keys;
			std::vector<EMouseButton> Buttons;
			std::vector<EGamepadButton> GamepadButtons;
			if (!ReadNames("Keys", Keys) || !ReadNames("MouseButtons", Buttons) ||
				!ReadNames("GamepadButtons", GamepadButtons))
			{
				return false;
			}
			std::array<float, static_cast<size_t>(EGamepadAxis::Count)> GamepadAxes{};
			if (const FJson* Value = FindArgument(Call.Args, "GamepadAxes"))
			{
				if (!Value->is_object())
				{
					return Call.Fail("\"GamepadAxes\" must be an object of numbers, such as { \"LeftX\": 1 }");
				}
				for (const auto& [Name, Position] : Value->items())
				{
					EGamepadAxis Axis = EGamepadAxis::Count;
					if (!LexFromString(Name, Axis) || !Position.is_number())
					{
						return Call.Fail("\"GamepadAxes\": \"" + Name +
										 "\" must be one of the names the description lists, and its value a number");
					}
					GamepadAxes[static_cast<size_t>(Axis)] = Position.get<float>();
				}
			}
			const auto ReadPair = [&Call](const char* Name, std::optional<glm::dvec2>& OutPair) -> bool
			{
				const FJson* Value = FindArgument(Call.Args, Name);
				if (Value == nullptr)
				{
					return true;
				}
				if (!Value->is_array() || Value->size() != 2 || !(*Value)[0].is_number() || !(*Value)[1].is_number())
				{
					return Call.Fail(std::string("\"") + Name + "\" must be two numbers, [x, y]");
				}
				OutPair = glm::dvec2((*Value)[0].get<double>(), (*Value)[1].get<double>());
				return true;
			};
			std::optional<glm::dvec2> Position;
			std::optional<glm::dvec2> ScreenSize;
			FEntity MouseOver;
			if (!ReadPair("MousePosition", Position) || !ReadPair("ScreenSize", ScreenSize) ||
				!ReadEntity(Call, "MouseOver", MouseOver, true))
			{
				return false;
			}
			if (ScreenSize && !(ScreenSize->x >= 1.0 && ScreenSize->y >= 1.0))
			{
				return Call.Fail("\"ScreenSize\" must be at least [1, 1]");
			}
			FInputState& Input = Editor.GetGameInput();
			if (!ScreenSize)
			{
				ScreenSize = Input.GetScreenSize().x > 0.0 ? Input.GetScreenSize() : glm::dvec2(800.0, 450.0);
			}
			if (!MouseOver.IsNull())
			{
				const std::vector<FWidgetRect> Layout =
					LayoutWidgets(Editor.GetSession().GetScene(), glm::vec2(*ScreenSize));
				const auto Found =
					std::find_if(Layout.begin(),
								 Layout.end(),
								 [MouseOver](const FWidgetRect& Rect) { return Rect.Entity == MouseOver; });
				if (Found == Layout.end())
				{
					return Call.Fail("\"MouseOver\" must be an entity with a Widget that is visible, and one in the "
									 "world where the game's camera sees it");
				}
				Position = glm::dvec2(Found->Min + Found->Size * 0.5f);
			}

			Input.SetScreenSize(*ScreenSize);
			FJson Held = FJson::array();
			for (uint8 Index = 1; Index < static_cast<uint8>(EKey::Count); ++Index)
			{
				const EKey Key = static_cast<EKey>(Index);
				const bool bDown = std::find(Keys.begin(), Keys.end(), Key) != Keys.end();
				Input.SetKey(Key, bDown);
				if (bDown)
				{
					Held.push_back(LexToString(Key));
				}
			}
			for (uint8 Index = 0; Index < static_cast<uint8>(EMouseButton::Count); ++Index)
			{
				const EMouseButton Button = static_cast<EMouseButton>(Index);
				Input.SetMouseButton(Button, std::find(Buttons.begin(), Buttons.end(), Button) != Buttons.end());
			}
			if (Position)
			{
				Input.SetCursorPosition(*Position);
			}
			for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadButton::Count); ++Index)
			{
				const EGamepadButton Button = static_cast<EGamepadButton>(Index);
				const bool bDown =
					std::find(GamepadButtons.begin(), GamepadButtons.end(), Button) != GamepadButtons.end();
				// The triggers are where their axes say, which is all the way when they are held as buttons.
				if (Button != EGamepadButton::LeftTrigger && Button != EGamepadButton::RightTrigger)
				{
					Input.SetGamepadButton(Button, bDown);
				}
				else if (bDown)
				{
					const bool bLeft = Button == EGamepadButton::LeftTrigger;
					GamepadAxes[static_cast<size_t>(bLeft ? EGamepadAxis::LeftTrigger : EGamepadAxis::RightTrigger)] =
						1.0f;
				}
			}
			for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadAxis::Count); ++Index)
			{
				Input.SetGamepadAxis(static_cast<EGamepadAxis>(Index), GamepadAxes[Index]);
			}
			Call.Result["Keys"] = std::move(Held);
			Call.Result["MousePosition"] = FJson::array({Input.GetCursorPosition().x, Input.GetCursorPosition().y});
			return true;
		});

	Add("FindPath",
		"Finds the way a character walks from one place to another over the scene's nav mesh, which the boxes of "
		"NavMeshBounds components ask for: Points, one after the other in straight lines over the ground, their Length "
		"in metres, and Partial, which is true if there is no way to the goal and this one ends where it gets closest "
		"to it",
		Arguments({{"From", PlaceProperty("Where the way starts")}, {"To", PlaceProperty("Where it is to go")}},
				  {"From", "To"}),
		false,
		[this](FAgentCall& Call)
		{
			glm::vec3 From(0.0f);
			glm::vec3 To(0.0f);
			if (!ReadPlace(Call, "From", From) || !ReadPlace(Call, "To", To))
			{
				return false;
			}
			INavigationSystem* const Navigation = Editor.GetNavigation();
			if (Navigation == nullptr)
			{
				return Call.Fail("This editor was built without navigation");
			}
			Navigation->UpdateNow(Editor.GetSession().GetScene());
			if (!Navigation->HasNavMesh())
			{
				return Call.Fail(
					"The scene has no nav mesh: it needs an entity with NavMeshBounds, whose box is around "
					"ground with solid colliders");
			}
			for (const auto& [Name, Place] : {std::pair("From", From), std::pair("To", To)})
			{
				glm::vec3 OnNavMesh;
				if (!Navigation->ProjectPointToNavigation(Place, OnNavMesh))
				{
					return Call.Fail(std::string("\"") + Name +
									 "\" is not near the nav mesh: no character can stand there");
				}
			}
			FNavigationPath Path;
			if (!Navigation->FindPath(From, To, Path))
			{
				return Call.Fail("No path was found");
			}
			FJson Points = FJson::array();
			for (const glm::vec3& Point : Path.Points)
			{
				Points.push_back(FJson::array({Point.x, Point.y, Point.z}));
			}
			Call.Result["Points"] = std::move(Points);
			Call.Result["Length"] = Path.GetLength();
			Call.Result["Partial"] = Path.bPartial;
			return true;
		});

	Add("Screenshot",
		"Renders the scene to a PNG file, as the editor camera sees it (optionally framing an entity) or as the game "
		"sees it through the scene's camera",
		Arguments(
			{{"Path", Property("string", "The PNG file to write, relative to the project folder or absolute")},
			 {"Width", Property("integer", "Width in pixels (default 800)")},
			 {"Height", Property("integer", "Height in pixels (default 450)")},
			 {"Camera", Property("string", "\"Editor\" (the default) or \"Scene\" (the scene's first camera)")},
			 {"Focus", EntityProperty("Editor camera only: an entity to frame, with its descendants")},
			 {"ShowNavMesh",
			  Property("boolean", "Editor camera only: shows where characters can walk in green (default false)")},
			 {"ParticleSeconds",
			  Property(
				  "number",
				  "How long the scene's particle systems have played in the image (default 2). While the game plays "
				  "they are as it has them, and this has no effect")}},
			{"Path"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Path;
			int64 Width = 800;
			int64 Height = 450;
			std::string CameraName = "Editor";
			FEntity Focus;
			bool bShowNavMesh = false;
			double ParticleSeconds = 2.0;
			if (!ReadString(Call, "Path", Path, true) || !ReadInteger(Call, "Width", 1, 4096, Width) ||
				!ReadInteger(Call, "Height", 1, 4096, Height) || !ReadString(Call, "Camera", CameraName, false) ||
				!ReadEntity(Call, "Focus", Focus, true) || !ReadBool(Call, "ShowNavMesh", bShowNavMesh) ||
				!ReadNumber(Call, "ParticleSeconds", 0.0, 3600.0, ParticleSeconds))
			{
				return false;
			}
			if (CameraName != "Editor" && CameraName != "Scene")
			{
				return Call.Fail("\"Camera\" must be \"Editor\" or \"Scene\"");
			}
			INavigationSystem* const Navigation = Editor.GetNavigation();
			if (bShowNavMesh && Navigation == nullptr)
			{
				return Call.Fail("This editor was built without navigation");
			}
			const FScene& Scene = Editor.GetSession().GetScene();
			FEditorCamera Camera = Editor.GetViewport().GetCamera();
			if (!Focus.IsNull())
			{
				const std::vector<FEntity> Subtree = CollectSubtree(Scene, Focus);
				if (const std::optional<FBounds> Bounds = Editor.GetRenderer().GetWorldBounds(Scene, Subtree))
				{
					Camera.Frame(Bounds->GetCenter(), glm::length(Bounds->GetExtent()) * 0.5f);
				}
				else
				{
					Camera.Frame(glm::vec3(Scene.GetWorldMatrix(Focus)[3]), 1.0f);
				}
			}

			FRenderDevice& Device = Editor.GetDevice();
			const uint32 TargetWidth = static_cast<uint32>(Width);
			const uint32 TargetHeight = static_cast<uint32>(Height);
			nvrhi::TextureHandle Target =
				Device.CreateRenderTarget(TargetWidth, TargetHeight, nvrhi::Format::RGBA8_UNORM, "Agent Screenshot");
			if (!Target)
			{
				return Call.Fail("Cannot create a render target of that size");
			}
			FRenderView View = Camera.GetView();
			std::vector<glm::vec3> NavMesh;
			if (bShowNavMesh && Navigation != nullptr)
			{
				Navigation->UpdateNow(Scene);
				NavMesh = MakeNavMeshOverlay(*Navigation);
				View.Overlay = NavMesh;
				if (!Navigation->HasNavMesh())
				{
					Call.Warnings.push_back("The scene has no nav mesh to show");
				}
			}
			Editor.ShowParticlesAfter(static_cast<float>(ParticleSeconds));
			const bool bRendered = Editor.GetRenderer().Render(Scene, Target, CameraName == "Scene" ? nullptr : &View);
			FImageData Image;
			Image.Width = TargetWidth;
			Image.Height = TargetHeight;
			const bool bRead = Device.ReadbackTexture(Target, Image.Pixels);
			Device.EndOffscreenFrame();
			if (!bRendered && !(CameraName == "Scene" && HasScreenWidgets(Scene)))
			{
				return Call.Fail(CameraName == "Scene" ? "The scene has no camera"
													   : "Rendering failed; GetLog says why");
			}
			const std::filesystem::path File = ResolvePath(Path);
			std::error_code Error;
			if (File.has_parent_path())
			{
				std::filesystem::create_directories(File.parent_path(), Error);
			}
			if (!bRead || !SavePng(PathToUtf8(File), Image))
			{
				return Call.Fail("Cannot write \"" + PathToUtf8(File) + "\"");
			}
			Call.Result["File"] = PathToUtf8(File);
			return true;
		});
}

// ---- Commands: the game's code ----

void FAgentApi::AddCodeCommands()
{
	Add("ListClasses",
		"The classes entities can run: Classes has the C++ ones for Actor components (the engine's and the game's, "
		"with the class each derives from; Abstract and NotPlaceable ones are not for entities), and Scripts the names "
		"of the C# ones for Script components",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			FJson Classes = FJson::array();
			for (const UClass* Class : Editor.GetGameplay().GetClasses().GetClasses())
			{
				FJson Entry{{"Name", Class->GetName()}};
				if (Class->GetSuperClass() != nullptr)
				{
					Entry["Parent"] = Class->GetSuperClass()->GetName();
				}
				Entry["Description"] = Class->GetDescription();
				Entry["Header"] = Class->GetHeader();
				if (Class->IsAbstract())
				{
					Entry["Abstract"] = true;
				}
				else if (!Class->IsPlaceable())
				{
					// The game makes these itself, as the world makes the game mode.
					Entry["NotPlaceable"] = true;
				}
				Classes.push_back(std::move(Entry));
			}
			Call.Result["Classes"] = std::move(Classes);
			IEditorScripting* Scripting = Editor.GetScripting();
			Call.Result["Scripts"] = Scripting != nullptr ? FJson(Scripting->GetScriptClasses()) : FJson::array();
			return true;
		});

	Add("DescribeClass",
		"A class's fields with the values new instances start with, in the format scenes store them, and the Component "
		"that runs it: Actor for C++ classes, Script for C# ones",
		Arguments(
			{{"Class",
			  Property("string",
					   "The C++ class without its A or U, such as \"Door\", or the full name of the C# one, such as "
					   "\"Game.Door\"")}},
			{"Class"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Class;
			if (!ReadString(Call, "Class", Class, true))
			{
				return false;
			}
			const std::vector<FScriptField>* Fields = Editor.GetGameplay().DescribeScript(Class);
			const bool bNative = Fields != nullptr;
			if (!bNative && Editor.GetScripting() != nullptr)
			{
				Fields = Editor.GetScripting()->DescribeScript(Class);
			}
			if (Fields == nullptr)
			{
				return Call.Fail("No class is called \"" + Class + "\" (or it is abstract); ListClasses lists them");
			}
			// Written the way scene files store the fields, so they can be passed back to SetComponents.
			FJson Entries = FormatClasses({FScriptEntry{Class, *Fields}}, bNative);
			Call.Result["Class"] = Class;
			Call.Result["Component"] = bNative ? "Actor" : "Script";
			Call.Result["Fields"] = std::move(Entries[0]["Fields"]);
			return true;
		});

	Add("CreateClass",
		"Writes a new C++ class into the project's Source folder, <Name>.h and <Name>.cpp, with functions to fill in "
		"such as BeginPlay and Tick. A project without C++ code is prepared for it first. Edit the files, then Compile",
		Arguments(
			{{"Name", Property("string", "Its name without the A or U that C++ puts before it, such as \"Door\"")},
			 {"Parent",
			  Property(
				  "string",
				  "The class it derives from (default Actor), by the same kind of name; ActorComponent for a "
				  "part of an actor, GameInstance for what lasts between levels (Project.json's GameInstance names "
				  "it), SaveGame for what the game saves")}},
			{"Name"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Name;
			std::string Parent = "Actor";
			if (!ReadString(Call, "Name", Name, true) || !ReadString(Call, "Parent", Parent, false))
			{
				return false;
			}
			const FClassTemplateResult Created = Editor.CreateClass(Name, Parent);
			if (!Created.bSuccess)
			{
				return Call.Fail(Created.Error);
			}
			const std::filesystem::path& Root = Editor.GetAssets().GetProjectRoot();
			Call.Result["Class"] = Created.CppName;
			Call.Result["Files"] = {PathToUtf8(Created.Header.lexically_relative(Root)),
									PathToUtf8(Created.Source.lexically_relative(Root))};
			return true;
		});

	Add("ReloadCode",
		"Loads the game's compiled code again. While playing, running scripts are replaced, and C++ code once play "
		"stops",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			if (!Editor.GetGameplay().HasModule() && Editor.GetScripting() == nullptr)
			{
				return Call.Fail("The project has no code");
			}
			return Editor.ReloadCode() || Call.Fail("Reloading failed; GetLog says why");
		});

	Add("Compile",
		"Compiles the project's code, C++ and C#, waits for it, and loads it when it succeeds; the result has the "
		"compilers' output",
		Arguments(),
		false,
		[this](FAgentCall& Call)
		{
			if (!Editor.CanCompile())
			{
				return Call.Fail(
					"The project has no code to compile: Project.json names no GameModule (CreateClass adds "
					"one) and no ScriptProject");
			}
			const FEditorLog& Log = Editor.GetLog();
			const size_t Since = Log.GetNumDropped() + Log.GetNumLines();
			if (!Editor.Compile())
			{
				return Call.Fail(Editor.IsCompiling() ? "The code is being compiled already"
													  : "The build could not be started; GetLog says why");
			}
			const bool bSucceeded = Editor.WaitForCompile();
			size_t Next = 0;
			Call.Result["Succeeded"] = bSucceeded;
			Call.Result["Output"] = ReadLog(Log, Since, ELogVerbosity::Verbose, "Build", Next);
			return bSucceeded || Call.Fail("Compiling failed; Output has the compilers' messages");
		});

	Add("ExportGame",
		"Exports the project as a game that runs without the editor into Path, a new or empty folder or one an earlier "
		"export wrote: the player named after the project, with the project's icon, Project.json, the content and the "
		"compiled code. Games with C# scripts get the .NET runtime in the DotNet folder, whose files are not listed. "
		"It "
		"exports the files on disk, so save the scene and compile first",
		Arguments({{"Path", Property("string", "The folder, relative to the project folder or absolute")}}, {"Path"}),
		false,
		[this](FAgentCall& Call)
		{
			std::string Path;
			if (!ReadString(Call, "Path", Path, true))
			{
				return false;
			}
			if (!Editor.CanExportGame())
			{
				return Call.Fail("This editor has no Player app to export games with");
			}
			const FGameExportResult Exported = Editor.ExportGame(ResolvePath(Path));
			Call.Warnings.insert(Call.Warnings.end(), Exported.Warnings.begin(), Exported.Warnings.end());
			if (!Exported.bSuccess)
			{
				return Call.Fail(Exported.Error);
			}
			Call.Result["Executable"] = PathToUtf8(Exported.Executable);
			// Hundreds that say nothing about the game.
			const std::string DotNetFolder = std::string(GameDotNetFolderName) + "/";
			FJson Files = FJson::array();
			for (const std::string& File : Exported.Files)
			{
				if (!File.starts_with(DotNetFolder))
				{
					Files.push_back(File);
				}
			}
			Call.Result["Files"] = std::move(Files);
			return true;
		});
}
