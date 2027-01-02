#include "Core/AssetManager.h"
#include "Core/EngineTypes.h"
#include "Core/Reflection.h"
#include "Editor/BlueprintEditor.h"
#include "Editor/EditorGameplay.h"
#include "Editor/ProjectSettings.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr const char* LiftFile = "Blueprints/Lift.blueprint";
constexpr const char* LiftText = R"({ "Format": "PolygonPounderBlueprint", "Version": 1, "Parent": "Pawn",
	"Variables": [ { "Name": "Speed", "Type": "Float", "Default": 2, "Editable": true } ],
	"Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Position": [0, 0], "Then": "2" },
		{ "Id": 2, "Type": "Print", "Position": [300, 0], "Inputs": { "Text": "3" } },
		{ "Id": 3, "Type": "GetVariable", "Position": [0, 120], "Variable": "Speed" } ] })";

/** The Blueprint Editor on a project with a Blueprint and a child of it, drawn headless. */
struct FBlueprintDriver
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_blueprint_editor";
	FHeadlessImGui Ui{ImVec2(1600.0f, 900.0f)};
	FTypeRegistry Types;
	FAssetManager Assets{Root};
	FEditorGameplay Gameplay;
	FProjectSettings Settings{MakeProject(Root)};
	FBlueprintEditor Window{Gameplay, Types, Assets, Settings};
	bool bSaved = false;

	FBlueprintDriver()
	{
		RegisterEngineTypes(Types);
		Gameplay.SetBlueprints(Root, Types, Assets);
		Window.Open(LiftFile);
		REQUIRE(Window.IsOpen());
		Frames(3);
	}

	~FBlueprintDriver()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	FBlueprintDriver(const FBlueprintDriver&) = delete;
	FBlueprintDriver& operator=(const FBlueprintDriver&) = delete;

	/** Before anything reads it. */
	static std::filesystem::path MakeProject(const std::filesystem::path& Root)
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root / "Blueprints");
		std::ofstream(Root / LiftFile) << LiftText;
		std::ofstream(Root / "Blueprints" / "FastLift.blueprint")
			<< R"({ "Format": "PolygonPounderBlueprint", "Version": 1, "Parent": "Lift" })";
		return Root;
	}

	void Frames(int32 Count)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			Ui.Frame([this] { bSaved |= Window.Draw(1.0 / 60.0); });
		}
	}

	FBlueprint& Get() { return Window.GetBlueprint(); }

	/** The part of the window with that name, such as "##Details". */
	static const ImGuiWindow* FindPart(std::string_view Name)
	{
		const std::string Text = "/" + std::string(Name) + "_";
		for (const ImGuiWindow* const Each : ImGui::GetCurrentContext()->Windows)
		{
			if (Each->WasActive && std::string_view(Each->Name).find(Text) != std::string_view::npos)
			{
				return Each;
			}
		}
		return nullptr;
	}

	static ImGuiID GetId(ImGuiID Seed, std::initializer_list<const char*> Path)
	{
		for (const char* const Name : Path)
		{
			Seed = ImHashStr(Name, 0, Seed);
		}
		return Seed;
	}

	/** Presses a button, ticks a box, opens a list or begins to type. */
	void Activate(ImGuiID Id)
	{
		ImGui::ActivateItemByID(Id);
		Frames(3);
	}

	void ActivateIn(const char* Part, std::initializer_list<const char*> Path)
	{
		const ImGuiWindow* const Found = FindPart(Part);
		REQUIRE(Found != nullptr);
		Activate(GetId(Found->ID, Path));
	}

	/** Chooses a line of the list that is open. */
	void Choose(const char* Line)
	{
		const ImGuiContext& Context = *ImGui::GetCurrentContext();
		REQUIRE(Context.OpenPopupStack.Size > 0);
		const ImGuiWindow* const Popup = Context.OpenPopupStack.back().Window;
		REQUIRE(Popup != nullptr);
		Activate(GetId(Popup->ID, {Line}));
	}

	void Type(const char* Text, ImGuiKey Last = ImGuiKey_Enter)
	{
		ImGuiIO& Io = ImGui::GetIO();
		const ImGuiKey Modifier = Io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
		Io.AddKeyEvent(Modifier, true);
		Io.AddKeyEvent(ImGuiKey_A, true);
		Frames(2);
		Io.AddKeyEvent(ImGuiKey_A, false);
		Io.AddKeyEvent(Modifier, false);
		Frames(2);
		Io.AddInputCharactersUTF8(Text);
		Frames(2);
		Io.AddKeyEvent(Last, true);
		Frames(2);
		Io.AddKeyEvent(Last, false);
		Frames(2);
	}

	void MoveTo(const glm::vec2& Place)
	{
		ImGui::GetIO().AddMousePosEvent(Place.x, Place.y);
		Frames(1);
	}

	void Button(ImGuiMouseButton Which, bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(Which, bDown);
		Frames(1);
	}

	std::string ReadFile(const char* Name) const
	{
		std::ifstream File(Root / Name);
		return std::string(std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>());
	}
};
} // namespace

TEST_CASE("The Blueprint Editor opens a Blueprint, and saves what was changed")
{
	FBlueprintDriver Driver;
	CHECK(Driver.Window.GetReference() == LiftFile);
	CHECK_FALSE(Driver.Window.IsModified());
	CHECK(Driver.Window.GetProblems().empty());
	CHECK(Driver.Get().Nodes.size() == 3);

	Driver.Get().Description = "Goes up";
	Driver.Frames(2);
	CHECK(Driver.Window.IsModified());
	CHECK_FALSE(Driver.bSaved);
	REQUIRE(Driver.Window.Save());
	Driver.Frames(1);
	CHECK(Driver.bSaved);
	CHECK_FALSE(Driver.Window.IsModified());
	CHECK(Driver.ReadFile(LiftFile).find("Goes up") != std::string::npos);

	Driver.Window.Close();
	Driver.Frames(2);
	CHECK_FALSE(Driver.Window.IsOpen());
	// What is no Blueprint, or not there, opens nothing.
	std::ofstream(Driver.Root / "Broken.blueprint") << "{";
	Driver.Window.Open("Broken.blueprint");
	CHECK_FALSE(Driver.Window.IsOpen());
	Driver.Window.Open("Gone.blueprint");
	CHECK_FALSE(Driver.Window.IsOpen());
}

TEST_CASE("The Blueprint Editor says what is wrong while the graph is edited")
{
	FBlueprintDriver Driver;
	Driver.Get().FindNode(3)->Settings["Variable"] = "Sped";
	Driver.Frames(2);
	REQUIRE(Driver.Window.GetProblems().size() == 1);
	CHECK(Driver.Window.GetProblems().front().Node == 3);
	// A click on the line below the graph goes to the node.
	const ImGuiWindow* const Problems = FBlueprintDriver::FindPart("##Problems");
	REQUIRE(Problems != nullptr);
	const int First = 0;
	Driver.Activate(ImHashStr(
		Driver.Window.GetProblems().front().Message.c_str(), 0, ImHashData(&First, sizeof(First), Problems->ID)));
	CHECK(Driver.Window.GetCanvas().GetSelection() == std::vector<uint32>{3});

	Driver.Get().FindNode(3)->Settings["Variable"] = "Speed";
	Driver.Frames(2);
	CHECK(Driver.Window.GetProblems().empty());
}

TEST_CASE("Variables of a Blueprint are added, renamed, changed and deleted in the Blueprint Editor")
{
	FBlueprintDriver Driver;
	Driver.ActivateIn("##Class", {"Variables", "+"});
	REQUIRE(Driver.Get().Variables.size() == 2);
	CHECK(Driver.Get().Variables.back().Name == "NewVariable");
	CHECK(Driver.Window.GetSelectedVariable() == "NewVariable");

	// The nodes that name a variable follow its name, and a name that is taken changes nothing.
	Driver.Window.SelectVariable("Speed");
	Driver.Frames(2);
	const ImGuiWindow* const Details = FBlueprintDriver::FindPart("##Details");
	REQUIRE(Details != nullptr);
	const auto InRow = [Details](const char* Row)
	{ return FBlueprintDriver::GetId(FBlueprintDriver::GetId(Details->ID, {"##Rows"}), {Row, "##Value"}); };
	Driver.Activate(InRow("Name"));
	Driver.Type("Pace");
	CHECK(Driver.Window.GetSelectedVariable() == "Pace");
	CHECK(Driver.Get().FindVariable("Pace") != nullptr);
	CHECK(Driver.Get().FindNode(3)->GetSetting("Variable") == "Pace");
	Driver.Activate(InRow("Name"));
	Driver.Type("NewVariable");
	CHECK(Driver.Get().FindVariable("Pace") != nullptr);
	Driver.Activate(InRow("Name"));
	Driver.Type("2 words");
	CHECK(Driver.Get().FindVariable("Pace") != nullptr);

	// Its default was a number, which a text is none of.
	Driver.Activate(InRow("Type"));
	Driver.Choose("String");
	CHECK(Driver.Get().FindVariable("Pace")->Type == FValueType(EValueKind::String));
	CHECK(Driver.Get().FindVariable("Pace")->Default.is_null());
	Driver.Activate(InRow("Default"));
	Driver.Type("quick");
	CHECK(Driver.Get().FindVariable("Pace")->Default == "quick");
	Driver.Activate(InRow("List"));
	CHECK(Driver.Get().FindVariable("Pace")->Type.bList);
	CHECK(Driver.Get().FindVariable("Pace")->Default.is_null());

	Driver.ActivateIn("##Details", {"Delete"});
	CHECK(Driver.Get().FindVariable("Pace") == nullptr);
	CHECK(Driver.Window.GetSelectedVariable().empty());
	// One step back is the whole of it.
	REQUIRE(Driver.Window.GetProblems().size() == 1);
}

TEST_CASE("The details of a node set its inputs and what it names")
{
	FBlueprintDriver Driver;
	Driver.Window.GetCanvas().Select({2});
	Driver.Frames(2);
	const ImGuiWindow* const Details = FBlueprintDriver::FindPart("##Details");
	REQUIRE(Details != nullptr);
	const auto InRow = [Details](int Node, const char* Row)
	{
		const ImGuiID Seed = ImHashData(&Node, sizeof(Node), Details->ID);
		return FBlueprintDriver::GetId(FBlueprintDriver::GetId(Seed, {"##Rows"}), {Row, "##Value"});
	};
	// What is connected has no field; without the line there is one.
	Driver.Get().FindNode(2)->Inputs.clear();
	Driver.Frames(1);
	Driver.Activate(InRow(2, "Text"));
	Driver.Type("Going up");
	REQUIRE(Driver.Get().FindNode(2)->Values.contains("Text"));
	CHECK(Driver.Get().FindNode(2)->Values.at("Text") == "Going up");

	Driver.Window.GetCanvas().Select({3});
	Driver.Frames(2);
	Driver.Get().Variables.push_back({"Height", EValueKind::Int, {}, false, {}});
	Driver.Activate(InRow(3, "Variable"));
	Driver.Choose("Height");
	CHECK(Driver.Get().FindNode(3)->GetSetting("Variable") == "Height");
	CHECK(Driver.Window.GetProblems().empty());
}

TEST_CASE("Events of one's own get parameters in the Blueprint Editor")
{
	FBlueprintDriver Driver;
	Driver.ActivateIn("##Class", {"Events", "+"});
	const FBlueprintNode* const Event = Driver.Get().FindCustomEvent("NewEvent");
	REQUIRE(Event != nullptr);
	const uint32 Id = Event->Id;
	REQUIRE(Driver.Window.GetCanvas().GetSelection() == std::vector<uint32>{Id});
	const ImGuiWindow* const Details = FBlueprintDriver::FindPart("##Details");
	REQUIRE(Details != nullptr);
	const int Number = static_cast<int>(Id);
	const ImGuiID Seed = ImHashData(&Number, sizeof(Number), Details->ID);
	Driver.Activate(FBlueprintDriver::GetId(Seed, {"Parameters", "+"}));
	Driver.Activate(FBlueprintDriver::GetId(Seed, {"Parameters", "+"}));
	REQUIRE(Driver.Get().FindNode(Id)->Parameters.size() == 2);
	CHECK(Driver.Get().FindNode(Id)->Parameters[1].Name == "Value2");

	const int First = 0;
	const ImGuiID Row = ImHashData(&First, sizeof(First), Seed);
	Driver.Activate(FBlueprintDriver::GetId(Row, {"##Name"}));
	Driver.Type("Floor");
	CHECK(Driver.Get().FindNode(Id)->Parameters[0].Name == "Floor");
	Driver.Activate(FBlueprintDriver::GetId(Row, {"X"}));
	REQUIRE(Driver.Get().FindNode(Id)->Parameters.size() == 1);
	CHECK(Driver.Get().FindNode(Id)->Parameters[0].Name == "Value2");

	const ImGuiID Rows = FBlueprintDriver::GetId(Seed, {"##Rows"});
	Driver.Activate(FBlueprintDriver::GetId(Rows, {"Name", "##Value"}));
	Driver.Type("Arrive");
	CHECK(Driver.Get().FindCustomEvent("Arrive") != nullptr);
}

TEST_CASE("The class defaults of a Blueprint are those of its parent until they are ticked")
{
	FBlueprintDriver Driver;
	Driver.Window.GetCanvas().Select({});
	Driver.Frames(2);
	const ImGuiWindow* const Details = FBlueprintDriver::FindPart("##Details");
	REQUIRE(Details != nullptr);
	const ImGuiID Row =
		FBlueprintDriver::GetId(FBlueprintDriver::GetId(Details->ID, {"##Rows"}), {"AutoPossessPlayer"});
	CHECK(Driver.Get().Defaults.empty());
	Driver.Activate(FBlueprintDriver::GetId(Row, {"##Own"}));
	REQUIRE(Driver.Get().Defaults.contains("AutoPossessPlayer"));
	CHECK(Driver.Get().Defaults.at("AutoPossessPlayer") == false);
	Driver.Activate(FBlueprintDriver::GetId(Row, {"##Value"}));
	CHECK(Driver.Get().Defaults.at("AutoPossessPlayer") == true);
	CHECK(Driver.Window.GetProblems().empty());
	Driver.Activate(FBlueprintDriver::GetId(Row, {"##Own"}));
	CHECK(Driver.Get().Defaults.empty());
}

TEST_CASE("A Blueprint gets another parent, but none that derives from it")
{
	FBlueprintDriver Driver;
	const ImGuiWindow* const Class = FBlueprintDriver::FindPart("##Class");
	REQUIRE(Class != nullptr);
	const ImGuiID Parent =
		FBlueprintDriver::GetId(FBlueprintDriver::GetId(Class->ID, {"##Rows"}), {"Parent", "##Value"});
	Driver.Activate(Parent);
	Driver.Choose("FastLift");
	CHECK(Driver.Get().Parent == "Pawn");
	Driver.Choose("Character");
	CHECK(Driver.Get().Parent == "Character");

	// From a child, a button leads to the parent.
	REQUIRE(Driver.Window.Save());
	Driver.Window.Open("Blueprints/FastLift.blueprint");
	Driver.Frames(3);
	REQUIRE(Driver.Window.GetReference() == "Blueprints/FastLift.blueprint");
	const ImGuiWindow* const Window = ImGui::FindWindowByName(BlueprintEditorName);
	REQUIRE(Window != nullptr);
	Driver.Activate(FBlueprintDriver::GetId(Window->ID, {"Open Parent"}));
	CHECK(Driver.Window.GetReference() == LiftFile);
}

TEST_CASE("Nodes are connected and added with the mouse in the Blueprint Editor")
{
	FBlueprintDriver Driver;
	FNodeGraphCanvas& Canvas = Driver.Window.GetCanvas();
	// From the way out of the event to nowhere: the menu has what can follow.
	const std::optional<glm::vec2> Exit = Canvas.FindPin({1, "Then", true});
	REQUIRE(Exit.has_value());
	Driver.MoveTo(*Exit);
	Driver.Button(ImGuiMouseButton_Left, true);
	Driver.MoveTo(*Exit + glm::vec2(30.0f, 120.0f));
	Driver.MoveTo(*Exit + glm::vec2(40.0f, 200.0f));
	Driver.Button(ImGuiMouseButton_Left, false);
	Driver.Frames(2);
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	// Search for it: Enter takes the first that is found.
	Driver.Type("Branch");
	REQUIRE(Driver.Get().Nodes.size() == 4);
	const FBlueprintNode& Added = Driver.Get().Nodes.back();
	CHECK(Added.Type == "Branch");
	CHECK(Driver.Get().FindNode(1)->Then.at("Then").Node == Added.Id);
	CHECK(Canvas.GetSelection() == std::vector<uint32>{Added.Id});

	const uint32 Id = Added.Id;
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
	Driver.Frames(2);
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
	Driver.Frames(2);
	CHECK(Driver.Get().FindNode(Id) == nullptr);
	CHECK(Driver.Get().FindNode(1)->Then.empty());
}
