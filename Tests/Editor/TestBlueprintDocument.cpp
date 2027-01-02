#include "../Gameplay/BlueprintFixture.h"
#include "Core/Project.h"
#include "Editor/BlueprintDocument.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// What the Blueprint Editor does to Blueprints, without its window.

namespace
{
/** A Blueprint of a door, as it is being edited, with the classes of the gameplay tests. */
struct FDocumentFixture : FBlueprintFixture
{
	FBlueprintContext Context = MakeContext("Gate");
	FBlueprint Blueprint = MakeBlueprint(R"({ "Parent": "TestDoor",
		"Variables": [ { "Name": "Speed", "Type": "Float" }, { "Name": "Names", "Type": "String[]" } ],
		"Nodes": [
			{ "Id": 1, "Type": "BeginPlay", "Position": [0, 0], "Then": "2" },
			{ "Id": 2, "Type": "Print", "Position": [300, 0], "Inputs": { "Text": "3" } },
			{ "Id": 3, "Type": "GetVariable", "Position": [0, 100], "Variable": "Speed" },
			{ "Id": 4, "Type": "CustomEvent", "Position": [0, 300], "Name": "Ring",
				"Parameters": [ { "Name": "Times", "Type": "Int" }, { "Name": "Who", "Type": "String" } ], "Then": "5" },
			{ "Id": 5, "Type": "Print", "Position": [300, 300], "Inputs": { "Text": "4.Who" } },
			{ "Id": 6, "Type": "Call", "Position": [600, 0], "Function": "Ring", "Inputs": { "Times": "7" },
				"Values": { "Who": "me" } },
			{ "Id": 7, "Type": "Round", "Position": [300, 150], "Inputs": { "Value": "3" } } ] })");

	std::vector<FBlueprintMenuEntry> MakeMenu(const std::optional<FGraphPinRef>& From = std::nullopt)
	{
		return MakeBlueprintMenu(Blueprint, Context, From);
	}

	/** The entry of a menu with that title, or null. */
	static const FBlueprintMenuEntry* Find(const std::vector<FBlueprintMenuEntry>& Menu, std::string_view Title)
	{
		const auto Found = std::find_if(
			Menu.begin(), Menu.end(), [Title](const FBlueprintMenuEntry& Entry) { return Entry.Item.Title == Title; });
		return Found != Menu.end() ? &*Found : nullptr;
	}

	std::vector<std::string> ListChoices(const char* Type, const char* Setting, const FBlueprintNode& Node)
	{
		FProjectInput Mappings;
		Mappings.Actions = {{"Jump", "Space"}, {"Jump", "J"}, {"Fire", "F"}};
		Mappings.Axes = {{"Move", "W", 1.0f}};
		const FBlueprintSettingType* const Found = FindBlueprintNodeType(Type)->FindSetting(Setting);
		REQUIRE(Found != nullptr);
		return ListBlueprintChoices(Blueprint, Context, Mappings, Node, *Found);
	}
	std::vector<std::string> ListChoices(const char* Type, const char* Setting)
	{
		FBlueprintNode Node;
		Node.Type = Type;
		return ListChoices(Type, Setting, Node);
	}
};

const FGraphNode& FindNode(const FGraphContent& Content, uint32 Id)
{
	const auto Found = std::find_if(
		Content.Nodes.begin(), Content.Nodes.end(), [Id](const FGraphNode& Node) { return Node.Id == Id; });
	REQUIRE(Found != Content.Nodes.end());
	return *Found;
}

const FGraphPin& FindPin(const std::vector<FGraphPin>& Pins, std::string_view Name)
{
	const auto Found =
		std::find_if(Pins.begin(), Pins.end(), [Name](const FGraphPin& Pin) { return Pin.Name == Name; });
	INFO(std::string(Name));
	REQUIRE(Found != Pins.end());
	return *Found;
}

bool Contains(const std::vector<std::string>& Names, std::string_view Name)
{
	return std::find(Names.begin(), Names.end(), Name) != Names.end();
}
} // namespace

TEST_CASE("The graph of a Blueprint is drawn with its pins, values, lines and problems")
{
	FDocumentFixture Fixture;
	FBlueprintNode Lost;
	Lost.Id = 8;
	Lost.Type = "NoSuchNode";
	Fixture.Blueprint.Nodes.push_back(Lost);
	const FGraphContent Content = MakeBlueprintContent(
		Fixture.Blueprint, Fixture.Context, std::vector<FBlueprintProblem>{{8, "One"}, {8, "Two"}});
	REQUIRE(Content.Nodes.size() == 8);

	const FGraphNode& Call = FindNode(Content, 6);
	CHECK(Call.Title == "Ring");
	CHECK(FindPin(Call.Inputs, BlueprintEntryName).Shape == EGraphPinShape::Arrow);
	CHECK(FindPin(Call.Inputs, BlueprintEntryName).Label.empty());
	CHECK(FindPin(Call.Inputs, "Who").Value == "me");
	CHECK(FindPin(Call.Inputs, "Times").Value == "0");
	CHECK(FindPin(Call.Inputs, "Who").Color != FindPin(Call.Inputs, "Times").Color);
	CHECK(FindNode(Content, 3).Title == "Get Speed");
	CHECK(FindNode(Content, 1).Color != FindNode(Content, 3).Color);
	CHECK(FindNode(Content, 8).Title == "NoSuchNode");
	CHECK(FindNode(Content, 8).Problem == "One\nTwo");

	// Lines name their pins in full, also where the file leaves the first one out.
	const auto HasLink = [&Content](const FGraphLink& Link)
	{ return std::find(Content.Links.begin(), Content.Links.end(), Link) != Content.Links.end(); };
	CHECK(Content.Links.size() == 6);
	CHECK(HasLink({1, BlueprintExitName, 2, BlueprintEntryName}));
	CHECK(HasLink({3, "Value", 2, "Text"}));
	CHECK(HasLink({4, "Who", 5, "Text"}));
}

TEST_CASE("Pins of a Blueprint connect where that means something, and let go again")
{
	FDocumentFixture Fixture;
	FBlueprint& Blueprint = Fixture.Blueprint;
	const auto Connect = [&](const FGraphLink& Link) { return ConnectBlueprintPins(Blueprint, Fixture.Context, Link); };

	// What is next: one way out leads to one node, in place of the one before.
	CHECK(Connect({1, "Then", 6, "Enter"}).empty());
	CHECK(Blueprint.FindNode(1)->Then.at("Then") == FBlueprintLink{6, {}});
	CHECK(Connect({3, "Value", 6, "Who"}).empty());
	CHECK(Blueprint.FindNode(6)->Inputs.at("Who") == FBlueprintLink{3, {}});
	CHECK(Connect({4, "Times", 6, "Times"}).empty());
	CHECK(Blueprint.FindNode(6)->Inputs.at("Times").Node == 4);

	const FBlueprint Before = Blueprint;
	CHECK_FALSE(Connect({1, "Then", 6, "Who"}).empty());
	CHECK_FALSE(Connect({3, "Value", 2, "Enter"}).empty());
	CHECK_FALSE(Connect({4, "Who", 7, "Value"}).empty());
	CHECK_FALSE(Connect({1, "No", 2, "Enter"}).empty());
	CHECK_FALSE(Connect({99, "Then", 2, "Enter"}).empty());
	// Nothing that is asked for its value can depend on itself.
	CHECK_FALSE(Connect({7, "Result", 7, "Value"}).empty());
	CHECK(Blueprint == Before);
	// A loop of what is next is none of that.
	CHECK(Connect({6, "Then", 6, "Enter"}).empty());

	BreakBlueprintPin(Blueprint, Fixture.Context, {3, "Value", true});
	CHECK(Blueprint.FindNode(2)->Inputs.empty());
	CHECK(Blueprint.FindNode(7)->Inputs.empty());
	CHECK(Blueprint.FindNode(6)->Inputs.size() == 1);
	BreakBlueprintPin(Blueprint, Fixture.Context, {6, "Times", false});
	CHECK(Blueprint.FindNode(6)->Inputs.empty());
	BreakBlueprintPin(Blueprint, Fixture.Context, {6, "Enter", false});
	CHECK(Blueprint.FindNode(1)->Then.empty());
	CHECK(Blueprint.FindNode(6)->Then.empty());
	BreakBlueprintPin(Blueprint, Fixture.Context, {4, "Then", true});
	CHECK(Blueprint.FindNode(4)->Then.empty());

	RemoveBlueprintNode(Blueprint, 4);
	CHECK(Blueprint.FindNode(4) == nullptr);
	CHECK(Blueprint.FindNode(5)->Inputs.empty());
}

TEST_CASE("The menu of a Blueprint has all kinds of nodes, and what the classes have")
{
	FDocumentFixture Fixture;
	const std::vector<FBlueprintMenuEntry> Menu = Fixture.MakeMenu();
	for (const char* const Title : {"Get Speed",
									"Set Speed",
									"Add to Names",
									"Length of Names",
									"Ring",
									"Branch",
									"Event Tick",
									"Open",
									"Event OnOpened",
									"Get Angle",
									"Set Locked"})
	{
		INFO(std::string(Title));
		CHECK(Fixture.Find(Menu, Title) != nullptr);
	}
	// What C++ alone may change, and what is not for Blueprints at all.
	CHECK(Fixture.Find(Menu, "Set Angle") == nullptr);
	CHECK(Fixture.Find(Menu, "Close") == nullptr);
	CHECK(std::none_of(Menu.begin(),
					   Menu.end(),
					   [](const FBlueprintMenuEntry& Entry)
					   { return Entry.Item.Title == "Get Secret" && Entry.Item.Category == "Class TestDoor"; }));
	// Every node that it offers fits together as it is, but for what has to be chosen first.
	for (const FBlueprintMenuEntry& Entry : Menu)
	{
		INFO(Entry.Item.Title);
		CHECK_FALSE(Entry.Item.Category.empty());
		if (!Entry.Node.Settings.empty())
		{
			CHECK(GetBlueprintPins(Fixture.Blueprint, Entry.Node, Fixture.Context).Problem == "");
		}
	}

	// From a pin, only what can be connected to it.
	const std::vector<FBlueprintMenuEntry> After = Fixture.MakeMenu(FGraphPinRef{1, "Then", true});
	CHECK(Fixture.Find(After, "Branch") != nullptr);
	CHECK(Fixture.Find(After, "Ring") != nullptr);
	CHECK(Fixture.Find(After, "Event Tick") == nullptr);
	CHECK(Fixture.Find(After, "Get Speed") == nullptr);
	const std::vector<FBlueprintMenuEntry> Before = Fixture.MakeMenu(FGraphPinRef{7, "Value", false});
	CHECK(Fixture.Find(Before, "Get Speed") != nullptr);
	CHECK(Fixture.Find(Before, "Branch") == nullptr);
}

TEST_CASE("A node from the menu is connected to the pin that the menu was opened from")
{
	FDocumentFixture Fixture;
	FBlueprint& Blueprint = Fixture.Blueprint;
	FBlueprintNode Branch;
	Branch.Type = "Branch";
	const uint32 First =
		AddBlueprintNode(Blueprint, Fixture.Context, Branch, glm::vec2(10.0f, 20.0f), FGraphPinRef{1, "Then", true});
	CHECK(First == 8);
	CHECK(Blueprint.FindNode(First)->Position == glm::vec2(10.0f, 20.0f));
	CHECK(Blueprint.FindNode(1)->Then.at("Then").Node == First);

	FBlueprintNode Get;
	Get.Type = "GetVariable";
	Get.Settings["Variable"] = "Speed";
	const uint32 Second =
		AddBlueprintNode(Blueprint, Fixture.Context, Get, glm::vec2(0.0f), FGraphPinRef{7, "Value", false});
	CHECK(Blueprint.FindNode(7)->Inputs.at("Value").Node == Second);

	// Events of one's own do not share a name.
	FBlueprintNode Event;
	Event.Type = "CustomEvent";
	const uint32 Third = AddBlueprintNode(Blueprint, Fixture.Context, Event, glm::vec2(0.0f));
	const uint32 Fourth = AddBlueprintNode(Blueprint, Fixture.Context, Event, glm::vec2(0.0f));
	CHECK(Blueprint.FindNode(Third)->GetSetting("Name") == "NewEvent");
	CHECK(Blueprint.FindNode(Fourth)->GetSetting("Name") == "NewEvent2");
}

TEST_CASE("Nodes of a Blueprint are copied with the lines between them")
{
	FDocumentFixture Fixture;
	FBlueprint& Blueprint = Fixture.Blueprint;
	CHECK(CopyBlueprintNodes(Blueprint, std::vector<uint32>{}).empty());
	CHECK(PasteBlueprintNodes(Blueprint, "no nodes", glm::vec2(0.0f)).empty());
	CHECK(PasteBlueprintNodes(Blueprint, "{}", glm::vec2(0.0f)).empty());

	const std::vector<uint32> Copied{1, 2, 4};
	const std::vector<uint32> Pasted =
		PasteBlueprintNodes(Blueprint, CopyBlueprintNodes(Blueprint, Copied), glm::vec2(1000.0f, 500.0f));
	REQUIRE(Pasted == std::vector<uint32>{8, 9, 10});
	CHECK(Blueprint.FindNode(8)->Then.at("Then").Node == 9);
	// The variable that the text came from was not copied.
	CHECK(Blueprint.FindNode(9)->Inputs.empty());
	CHECK(Blueprint.FindNode(8)->Position == glm::vec2(1000.0f, 500.0f));
	CHECK(Blueprint.FindNode(9)->Position == glm::vec2(1300.0f, 500.0f));
	CHECK(Blueprint.FindNode(10)->GetSetting("Name") == "Ring2");

	const std::vector<uint32> Doubled = DuplicateBlueprintNodes(Blueprint, std::vector<uint32>{2});
	REQUIRE(Doubled.size() == 1);
	CHECK(Blueprint.FindNode(Doubled.front())->Position == glm::vec2(340.0f, 40.0f));
	CHECK(DuplicateBlueprintNodes(Blueprint, std::vector<uint32>{}).empty());
}

TEST_CASE("Another setting of a node takes what its lost pins had with it")
{
	FDocumentFixture Fixture;
	FBlueprint& Blueprint = Fixture.Blueprint;
	// Ring has Times and Who, and Open neither.
	SetBlueprintSetting(Blueprint, Fixture.Context, 6, "Function", "Open");
	CHECK(Blueprint.FindNode(6)->Inputs.empty());
	CHECK(Blueprint.FindNode(6)->Values.empty());

	// One that names nothing keeps them, for when that is put right.
	SetBlueprintSetting(Blueprint, Fixture.Context, 3, "Variable", "Sped");
	CHECK(Blueprint.FindNode(2)->Inputs.size() == 1);
	SetBlueprintSetting(Blueprint, Fixture.Context, 3, "Variable", "");
	CHECK(Blueprint.FindNode(3)->Settings.empty());

	// An event without the parameter that another node reads.
	Blueprint.FindNode(4)->Parameters.pop_back();
	RemoveLostPins(Blueprint, Fixture.Context, 4);
	CHECK(Blueprint.FindNode(5)->Inputs.empty());
	CHECK(Blueprint.FindNode(4)->Then.size() == 1);
}

TEST_CASE("What is renamed in a Blueprint is renamed in its nodes")
{
	FDocumentFixture Fixture;
	FBlueprint& Blueprint = Fixture.Blueprint;
	RenameBlueprintVariable(Blueprint, "Speed", "Pace");
	CHECK(Blueprint.FindVariable("Pace") != nullptr);
	CHECK(Blueprint.FindNode(3)->GetSetting("Variable") == "Pace");
	RenameBlueprintEvent(Blueprint, "Ring", "Chime");
	CHECK(Blueprint.FindCustomEvent("Chime") != nullptr);
	CHECK(Blueprint.FindNode(6)->GetSetting("Function") == "Chime");
	CHECK(FindBlueprintCalls(Blueprint, "Chime") == std::vector<uint32>{6});
	RenameBlueprintParameter(Blueprint, 4, 1, "Guest");
	CHECK(Blueprint.FindNode(5)->Inputs.at("Text").Pin == "Guest");
	CHECK(Blueprint.FindNode(6)->Values.at("Guest") == "me");
	RenameBlueprintParameter(Blueprint, 4, 0, "Count");
	CHECK(Blueprint.FindNode(6)->Inputs.at("Count").Node == 7);
	CHECK(CheckBlueprint(Blueprint, Fixture.Context).empty());

	CHECK(MakeBlueprintName(Blueprint, "Pace") == "Pace2");
	CHECK(MakeBlueprintName(Blueprint, "Chime") == "Chime2");
	CHECK(MakeBlueprintName(Blueprint, "Free") == "Free");
}

TEST_CASE("The settings of nodes offer what there is to name")
{
	FDocumentFixture Fixture;
	CHECK(Contains(Fixture.ListChoices("GetVariable", "Variable"), "Speed"));
	CHECK(Contains(Fixture.ListChoices("GetVariable", "Variable"), "Angle"));
	CHECK_FALSE(Contains(Fixture.ListChoices("GetVariable", "Variable"), "Names"));
	CHECK_FALSE(Contains(Fixture.ListChoices("SetVariable", "Variable"), "Angle"));
	CHECK(Fixture.ListChoices("ListAdd", "Variable") == std::vector<std::string>{"Names", "Visitors"});
	CHECK(Contains(Fixture.ListChoices("Call", "Function"), "Ring"));
	CHECK(Contains(Fixture.ListChoices("Call", "Function"), "Open"));
	CHECK(Fixture.ListChoices("SetTimer", "Event") == std::vector<std::string>{"Ring"});
	CHECK(Contains(Fixture.ListChoices("NativeEvent", "Name"), "OnOpened"));
	CHECK(Contains(Fixture.ListChoices("Cast", "Class"), "Pawn"));
	CHECK(Fixture.ListChoices("InputAction", "Action") == std::vector<std::string>{"Jump", "Fire"});
	CHECK(Fixture.ListChoices("InputAxis", "Axis") == std::vector<std::string>{"Move"});
	CHECK(Contains(Fixture.ListChoices("InputKey", "Key"), "Space"));
	CHECK_FALSE(Contains(Fixture.ListChoices("InputKey", "Key"), "MouseX"));
	CHECK(Contains(Fixture.ListChoices("PlaySound", "Group"), "Music"));
	CHECK(Contains(Fixture.ListChoices("GetComponentValue", "Component"), "PointLight"));

	FBlueprintNode Light;
	Light.Type = "GetComponentValue";
	Light.Settings["Component"] = "PointLight";
	CHECK(Contains(Fixture.ListChoices("GetComponentValue", "Property", Light), "Intensity"));
	FBlueprintNode Other;
	Other.Type = "Call";
	Other.Settings["Class"] = "Pawn";
	CHECK(Contains(Fixture.ListChoices("Call", "Function", Other), "AddMovementInput"));
	CHECK_FALSE(Contains(Fixture.ListChoices("Call", "Function", Other), "Ring"));
}

TEST_CASE("A new Blueprint has nothing wrong with it, and one without places gets them")
{
	FDocumentFixture Fixture;
	FBlueprint New = MakeNewBlueprint();
	CHECK(CheckBlueprint(New, Fixture.Context).empty());
	const FBlueprint Before = New;
	ArrangeBlueprint(New, Fixture.Context);
	CHECK(New == Before);

	for (FBlueprintNode& Node : Fixture.Blueprint.Nodes)
	{
		Node.Position = glm::vec2(0.0f);
	}
	ArrangeBlueprint(Fixture.Blueprint, Fixture.Context);
	CHECK(Fixture.Blueprint.FindNode(1)->Position.x < Fixture.Blueprint.FindNode(2)->Position.x);
	CHECK(Fixture.Blueprint.FindNode(4)->Position.x < Fixture.Blueprint.FindNode(5)->Position.x);
}

TEST_CASE("Values of Blueprints are shown as short as they can be")
{
	CHECK(FormatBlueprintValue(nullptr).empty());
	CHECK(FormatBlueprintValue("Sounds/Step.wav") == "Sounds/Step.wav");
	CHECK(FormatBlueprintValue(0.25f) == "0.25");
	CHECK(FormatBlueprintValue(3) == "3");
	CHECK(FormatBlueprintValue(true) == "true");
	CHECK(FormatBlueprintValue(*ParseJson("[1, 0.5, 0.0]")) == "1, 0.5, 0");
}
