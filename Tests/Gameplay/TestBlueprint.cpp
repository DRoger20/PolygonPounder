#include "../LogCapture.h"
#include "BlueprintFixture.h"
#include "Core/AssetManager.h"
#include "Core/System.h"
#include "Gameplay/GameplayHost.h"
#include "Gameplay/ValueType.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
/** A folder of Blueprint files, removed afterwards. */
struct FBlueprintFolder
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_blueprints";

	FBlueprintFolder() { std::filesystem::remove_all(Root); }
	~FBlueprintFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FBlueprintFolder(const FBlueprintFolder&) = delete;
	FBlueprintFolder& operator=(const FBlueprintFolder&) = delete;

	/** Writes one of a text as MakeBlueprint has it. */
	void Write(const std::string& Path, const std::string& Text) const
	{
		FJson Json = *ParseJson(Text);
		Json["Format"] = FBlueprint::FormatName;
		Json["Version"] = FBlueprint::FormatVersion;
		std::filesystem::create_directories((Root / Path).parent_path());
		REQUIRE(SaveJsonFile(Root / Path, Json));
	}
};

/** What is wrong with a Blueprint of a text, as "node: message" lines. */
std::string GetProblems(FBlueprintFixture& Fixture, const std::string& Text, const char* ClassName = "Checked")
{
	std::string Problems;
	for (const FBlueprintProblem& Problem : CheckBlueprint(MakeBlueprint(Text), Fixture.MakeContext(ClassName)))
	{
		Problems += std::to_string(Problem.Node) + ": " + Problem.Message + "\n";
	}
	return Problems;
}

/** The same of an actor's with these nodes. */
std::string GetNodeProblems(FBlueprintFixture& Fixture, const std::string& Nodes)
{
	return GetProblems(
		Fixture,
		R"({ "Variables": [{ "Name": "Health", "Type": "Float" }, { "Name": "Names", "Type": "String[]" }],
		"Nodes": )" +
			Nodes + " }");
}

bool Contains(const std::string& Text, const char* Part)
{
	INFO(Text);
	const bool bContains = Text.find(Part) != std::string::npos;
	CHECK(bContains);
	return bContains;
}
} // namespace

TEST_CASE("The types of values have names, and are made of each other where that makes sense")
{
	for (const FValueType& Type : GetValueTypes())
	{
		FValueType List = Type;
		List.bList = true;
		CHECK(FindValueType(LexToString(Type)) == Type);
		CHECK(FindValueType(LexToString(List)) == List);
		CHECK_FALSE(CanConvertValue(List, Type));
		CHECK(CanConvertValue(Type, Type));
	}
	CHECK(LexToString(FValueType(EAssetType::Sound)) == "Sound");
	CHECK_FALSE(FindValueType("Exec").has_value());
	CHECK_FALSE(FindValueType("Number").has_value());
	CHECK_FALSE(FindValueType("").has_value());

	const auto Convert = [](const FDynamicValue& Value, EValueKind From, EValueKind To)
	{
		REQUIRE(CanConvertValue(From, To));
		return ConvertValue(Value, From, To);
	};
	CHECK(Convert(3, EValueKind::Int, EValueKind::Float) == FDynamicValue(3.0f));
	CHECK(Convert(-2.7f, EValueKind::Float, EValueKind::Int) == FDynamicValue(-2));
	CHECK(Convert(1.0e20f, EValueKind::Float, EValueKind::Int).index() == FDynamicValue(0).index());
	CHECK(Convert(true, EValueKind::Bool, EValueKind::String) == FDynamicValue(std::string("true")));
	CHECK(Convert(0.5f, EValueKind::Float, EValueKind::String) == FDynamicValue(std::string("0.5")));
	CHECK_FALSE(CanConvertValue(EValueKind::String, EValueKind::Float));
	CHECK_FALSE(CanConvertValue(EValueKind::Exec, EValueKind::String));
	CHECK_FALSE(CanConvertValue(FValueType(EAssetType::Sound), FValueType(EAssetType::Mesh)));
}

TEST_CASE("A Blueprint is written as it was read")
{
	const std::string Text = R"({ "Parent": "Pawn", "Description": "Goes up and down",
		"Defaults": { "AutoPossessPlayer": true },
		"Variables": [{ "Name": "Height", "Type": "Float", "Default": 2.5, "Editable": true, "Description": "In metres" },
			{ "Name": "Stops", "Type": "Vector[]", "Default": [[0, 1, 0], [0, 2, 0]] }],
		"Nodes": [
			{ "Id": 1, "Type": "Tick", "Position": [-100, 20], "Then": "2" },
			{ "Id": 2, "Type": "Branch", "Inputs": { "Condition": "3.Result" }, "Then": { "True": "4", "False": "5.Reverse" } },
			{ "Id": 3, "Type": "Greater", "Position": [0, 200], "Inputs": { "A": "1" }, "Values": { "B": 0.5 } },
			{ "Id": 4, "Type": "Call", "Class": "Actor", "Function": "Destroy" },
			{ "Id": 5, "Type": "PlayOverTime", "Values": { "Seconds": 2 } },
			{ "Id": 9, "Type": "CustomEvent", "Name": "Stop", "Parameters": [{ "Name": "Hard", "Type": "Bool" }] }] })";
	const FBlueprint Blueprint = MakeBlueprint(Text);
	CHECK(Blueprint.Parent == "Pawn");
	REQUIRE(Blueprint.Nodes.size() == 6);
	CHECK(Blueprint.FindNode(2)->Then.at("False") == FBlueprintLink{5, "Reverse"});
	CHECK(Blueprint.FindNode(1)->Position == glm::vec2(-100.0f, 20.0f));
	CHECK(Blueprint.FindCustomEvent("Stop") == Blueprint.FindNode(9));
	CHECK(Blueprint.FindCustomEvent("") == nullptr);
	CHECK(Blueprint.FindVariable("Stops")->Type.bList);
	CHECK(Blueprint.MakeNodeId() == 10);

	const FJson Json = WriteBlueprint(Blueprint);
	std::vector<std::string> Warnings;
	std::string Error;
	const std::optional<FBlueprint> Again = ReadBlueprint(Json, Warnings, Error);
	REQUIRE(Again.has_value());
	CHECK(Warnings.empty());
	CHECK(*Again == Blueprint);
	CHECK(WriteBlueprint(*Again) == Json);
}

TEST_CASE("Parts of a Blueprint that cannot be read are left out, and named")
{
	std::string Error;
	std::vector<std::string> Warnings;
	CHECK_FALSE(ReadBlueprint(*ParseJson(R"({ "Format": "Something" })"), Warnings, Error).has_value());
	CHECK(Contains(Error, "no Blueprint"));
	CHECK_FALSE(ReadBlueprint(*ParseJson(R"({ "Format": "PolygonPounderBlueprint", "Version": 99 })"), Warnings, Error)
					.has_value());
	CHECK(Contains(Error, "Version"));
	CHECK_FALSE(ReadBlueprint(FJson::array(), Warnings, Error).has_value());

	const std::optional<FBlueprint> Blueprint =
		ReadBlueprint(*ParseJson(R"({ "Format": "PolygonPounderBlueprint", "Version": 1, "Defaults": 5,
		"Variables": [{ "Name": "1st", "Type": "Int" }, { "Name": "A", "Type": "Number" }, { "Name": "B", "Type": "Int" },
			{ "Name": "B", "Type": "Int" }, { "Name": "C", "Type": "Int[]", "Editable": true }, 7],
		"Nodes": [{ "Type": "Tick" }, { "Id": 1 }, { "Id": 2, "Type": "Tick" }, { "Id": 2, "Type": "Tick" }, "3",
			{ "Id": 4, "Type": "Add", "Position": "left", "Inputs": { "A": "x.Result" }, "Then": 2, "Odd": 3 }] })"),
					  Warnings,
					  Error);
	REQUIRE(Blueprint.has_value());
	CHECK(Blueprint->Variables.size() == 2);
	CHECK(Blueprint->Nodes.size() == 2);
	CHECK(Blueprint->FindNode(4)->Then.at("Then").Node == 2);
	CHECK(Warnings.size() == 13);
}

TEST_CASE("What does not fit together in a Blueprint is said, at the node where it is")
{
	FBlueprintFixture Fixture;
	const auto Check = [&Fixture](const char* Nodes, const char* Expected)
	{ Contains(GetNodeProblems(Fixture, Nodes), Expected); };
	CHECK(GetNodeProblems(Fixture, "[]").empty());
	Check(R"([{ "Id": 3, "Type": "Explode" }])", "3: ");
	Check(R"([{ "Id": 3, "Type": "Explode" }])", "Explode");
	Check(R"([{ "Id": 1, "Type": "Print", "Inputs": { "Text": "9" } }])",
		  "1: Text comes from node 9, which is not there");
	Check(R"([{ "Id": 1, "Type": "Print", "Inputs": { "Words": "1" } }])", "There are Text");
	Check(R"([{ "Id": 1, "Type": "Print", "Inputs": { "Text": "2.Sum" } }, { "Id": 2, "Type": "Add" }])",
		  "It has Result");
	Check(R"([{ "Id": 1, "Type": "Branch", "Inputs": { "Condition": "2" } }, { "Id": 2, "Type": "MakeVector" }])",
		  "Condition must be a Bool, and what comes in is a Vector");
	Check(R"([{ "Id": 1, "Type": "Tick", "Then": "2" }, { "Id": 2, "Type": "Add" }])", "which cannot be entered");
	Check(R"([{ "Id": 1, "Type": "Tick", "Then": "7" }])", "leads to node 7, which is not there");
	Check(R"([{ "Id": 1, "Type": "Tick", "Then": { "Later": "1" } }])", "a way out called \"Later\"");
	Check(R"([{ "Id": 1, "Type": "Tick", "Then": "2.Out" }, { "Id": 2, "Type": "Gate" }])", "no way in called \"Out\"");
	Check(R"([{ "Id": 1, "Type": "Add", "Values": { "A": "much" } }])", "1: A is not usable: ");
	Check(R"([{ "Id": 1, "Type": "SpawnActor", "Values": { "Class": "Dragon" } }])", "no class called Dragon");
	Check(
		R"([{ "Id": 1, "Type": "Add", "Inputs": { "A": "2" } }, { "Id": 2, "Type": "Negate", "Inputs": { "Value": "1" } }])",
		"depends on what it gives");
	Check(R"([{ "Id": 1, "Type": "GetVariable", "Variable": "Mana" }])", "Mana");
	Check(R"([{ "Id": 1, "Type": "GetVariable", "Variable": "Names" }])", "Names is a list");
	Check(R"([{ "Id": 1, "Type": "ListAdd", "Variable": "Health" }])", "Health");
	Check(R"([{ "Id": 1, "Type": "Call", "Class": "Actor", "Function": "Fly" }])", "Fly");
	Check(R"([{ "Id": 1, "Type": "Call", "Class": "Ghost", "Function": "Fly" }])", "Ghost");
	Check(R"([{ "Id": 1, "Type": "NativeEvent", "Name": "Jumped" }])", "Actor has no event called \"Jumped\"");
	Check(R"([{ "Id": 1, "Type": "SetTimer", "Event": "Ring" }])", "Ring");
	Check(R"([{ "Id": 1, "Type": "GetComponentValue", "Component": "Engine", "Property": "Power" }])",
		  "no component called Engine");
	Check(R"([{ "Id": 1, "Type": "GetComponentValue", "Component": "Camera", "Property": "Power" }])", "Power");
	Check(R"([{ "Id": 1, "Type": "InputKey", "Key": "Any" }])", "Any");
	Check(R"([{ "Id": 1, "Type": "CustomEvent", "Name": "Tick" }])", "the engine has an event of that name");
	Check(R"([{ "Id": 1, "Type": "CustomEvent", "Name": "Destroy" }])", "Actor has a function of that name");
	Check(R"([{ "Id": 1, "Type": "CustomEvent", "Name": "Go" }, { "Id": 2, "Type": "CustomEvent", "Name": "Go" }])",
		  "2: The event cannot be called \"Go\": there is another event of that name");

	Contains(GetProblems(Fixture, R"({ "Parent": "Unicorn" })"), "no class called Unicorn");
	Contains(GetProblems(Fixture, R"({ "Parent": "SaveGame" })"),
			 "only from actors, actor components and the game instance");
	Contains(GetProblems(Fixture, R"({ "Parent": "TestActor", "Defaults": { "Size": "big", "Weight": 3 } })"),
			 "The Defaults' Size is not used");
	Contains(GetProblems(Fixture, R"({ "Parent": "TestActor", "Defaults": { "Weight": 3 } })"),
			 "no editable property called Weight");
	Contains(GetProblems(Fixture, R"({ "Parent": "TestActor", "Variables": [{ "Name": "Speed", "Type": "Int" }] })"),
			 "TestActor has a property called Speed: rename the variable");
	Contains(GetProblems(Fixture, R"({ "Variables": [{ "Name": "A", "Type": "Int", "Default": "x" }] })"),
			 "cannot begin as its Default");
}

TEST_CASE("The rest of a graph runs when one of its nodes does not fit")
{
	FBlueprintFixture Fixture;
	FBlueprint Blueprint =
		MakeBlueprint(R"({ "Parent": "Actor", "Variables": [{ "Name": "Count", "Type": "Int" }], "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Count", "Values": { "Value": 1 }, "Then": "3" },
		{ "Id": 3, "Type": "Explode", "Then": "4" },
		{ "Id": 4, "Type": "SetVariable", "Variable": "Count", "Values": { "Value": 2 } },
		{ "Id": 5, "Type": "Tick" }] })");
	FBlueprintClass Class(std::move(Blueprint), "Broken", "Broken.blueprint", *AActor::StaticClass(), nullptr);
	Class.Compile(Fixture.MakeContext("Broken"));
	// What leads to the node that is wrong is not wrong itself.
	REQUIRE(Class.GetProblems().size() == 1);
	CHECK(Class.GetProblems().front().Node == 3);
	REQUIRE(Fixture.Classes.Add(&Class.GetClass()));
	const FEntity Entity = Fixture.AddActor("Broken", "Broken");
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Get<int32>(Entity, "Count") == 1);
	Fixture.World.reset();
}

TEST_CASE("The Blueprints of a project are found in its folders, in whatever order they need each other")
{
	const FBlueprintFolder Folder;
	Folder.Write("A/Boss.blueprint", R"({ "Parent": "Enemy" })");
	Folder.Write("Enemy.blueprint",
				 R"({ "Parent": "Pawn", "Nodes": [{ "Id": 1, "Type": "ForEachActor", "Class": "Boss" }] })");
	Folder.Write("Z/Enemy.blueprint", R"({ "Parent": "Actor" })");
	Folder.Write("Actor.blueprint", R"({ "Parent": "Pawn" })");
	Folder.Write("Two words.blueprint", R"({ "Parent": "Actor" })");
	Folder.Write("Round.blueprint", R"({ "Parent": "Trip" })");
	Folder.Write("Trip.blueprint", R"({ "Parent": "Round" })");
	Folder.Write("Intermediate/Hidden.blueprint", R"({ "Parent": "Actor" })");
	std::ofstream(Folder.Root / "Empty.blueprint") << "{";

	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FClassRegistry Classes;
	FBlueprintLibrary Library;
	FScopedLogCapture Log;
	Library.Load(Folder.Root, Classes, &Types, nullptr);
	REQUIRE(Library.GetFiles().size() == 8);
	const UClass* const Boss = Classes.Find("Boss");
	REQUIRE(Boss != nullptr);
	CHECK(Boss->IsChildOf(APawn::StaticClass()));
	CHECK(Boss->IsPlaceable());
	CHECK(Boss->GetHeader() == "A/Boss.blueprint");
	CHECK(Classes.Find("Hidden") == nullptr);
	CHECK(Classes.Find("Actor") == AActor::StaticClass());
	REQUIRE(Library.FindFile("Boss") != nullptr);
	CHECK(Library.FindFile("Boss")->Problems.empty());
	CHECK(Library.FindFile("Trip") == nullptr);
	CHECK(Log.Count("Actor.blueprint: the game has a class called Actor already") == 1);
	CHECK(Log.Count("another Blueprint is called Enemy too") == 1);
	CHECK(Log.Count("there is no class called Trip") == 1);
	CHECK(Log.Count("Empty.blueprint: ") == 1);
	CHECK(Log.Count("Two words.blueprint: ") == 1);

	Library.Unload(Classes);
	CHECK(Classes.Find("Boss") == nullptr);
	CHECK(Library.GetFiles().empty());
}

TEST_CASE("The host of a game's code has its Blueprints, which scenes name as they name C++ classes")
{
	const FBlueprintFolder Folder;
	Folder.Write("Counter.blueprint",
				 R"({ "Parent": "Actor", "Variables": [{ "Name": "Count", "Type": "Int" }], "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Count", "Values": { "Value": 5 } }] })");
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Folder.Root);
	FGameplayHost Host(false);
	Host.LoadBlueprints(Folder.Root, Types, Assets);
	CHECK(Host.GetClasses().Find("Counter") != nullptr);

	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Counter");
	Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = {{"Counter", {}}};
	{
		FEngineLoop Loop;
		FGameplaySessionDesc Desc;
		Desc.Types = &Types;
		Desc.Assets = &Assets;
		Desc.Loop = &Loop;
		Loop.AddSystem(std::make_unique<FGameplaySessionSystem>(Host, Scene, Desc));
		Loop.Tick(Scene, 0.1);
		const std::vector<FScriptEntry> Live = Host.GetWorld()->GetLiveClasses(Entity);
		REQUIRE(Live.size() == 1);
		REQUIRE(Live.front().Fields.size() == 1);
		CHECK(Live.front().Fields.front() == FScriptField{"Count", 5});
	}

	// What changes on disk is there once they are loaded again.
	Folder.Write("Counter.blueprint", R"({ "Parent": "Nothing" })");
	Folder.Write("Other.blueprint", R"({ "Parent": "Actor" })");
	FScopedLogCapture Log;
	Host.LoadBlueprints(Folder.Root, Types, Assets);
	CHECK(Host.GetClasses().Find("Counter") == nullptr);
	CHECK(Host.GetClasses().Find("Other") != nullptr);
	CHECK(Log.Count("Counter.blueprint: there is no class called Nothing") == 1);
}
