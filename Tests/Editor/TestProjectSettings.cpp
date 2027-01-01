#include "Core/Json.h"
#include "Editor/ProjectSettings.h"
#include "Editor/ProjectSettingsPanel.h"
#include "Gameplay/ClassRegistry.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
/** A project folder with a Project.json as people write them: with a setting of their own and a wrong one. */
struct FProjectFolder
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_project_settings";
	std::filesystem::path File = Root / FProject::FileName;

	FProjectFolder()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		WriteFile(FProject::FileName, R"({ "Format": "PolygonPounderProject", "Version": 1, "Author": "Someone",
			"Name": "Pong", "GameModule": "Pong", "GameMode": "GameModeBase",
			"Input": { "Actions": [ { "Name": "Jump", "Key": "Space" }, { "Name": "Fire", "Key": "Banana" } ],
				"Axes": [ { "Name": "Move", "Key": "W" }, { "Name": "Move", "Key": "S", "Scale": -1 } ] },
			"Window": { "Width": "wide", "Height": 600 }, "ExportIgnore": ["*.psd"] })");
	}

	~FProjectFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	FProjectFolder(const FProjectFolder&) = delete;
	FProjectFolder& operator=(const FProjectFolder&) = delete;

	void WriteFile(const std::string& Path, const std::string& Text) const
	{
		std::filesystem::create_directories((Root / Path).parent_path());
		std::ofstream(Root / Path, std::ios::binary) << Text;
	}

	/** Changes the file as another program does, at a time that no earlier change of it has. */
	void WriteLater(const std::string& Text) const
	{
		const std::filesystem::file_time_type Before = std::filesystem::last_write_time(File);
		WriteFile(FProject::FileName, Text);
		std::filesystem::last_write_time(File, Before + std::chrono::seconds(5));
	}

	FJson ReadFile() const
	{
		std::string Error;
		const std::optional<FJson> Document = LoadJsonFile(File, &Error);
		REQUIRE_MESSAGE(Document.has_value(), Error);
		return *Document;
	}

	FProject ReadProject() const { return LoadProject(ReadFile()).Project; }
};

/** Draws the Project Settings window headless, and uses its items by their names. */
struct FSettingsDriver
{
	FProjectFolder Folder;
	FHeadlessImGui Ui;
	FClassRegistry Classes;
	FProjectSettingsPanel Panel{Folder.Root};
	/** Whether any frame said that the settings changed, since it was last looked at. */
	bool bChanged = false;

	explicit FSettingsDriver(EProjectSettingsPage Page)
	{
		Panel.Open();
		Panel.ShowPage(Page);
		Frames(3);
		REQUIRE_FALSE(TakeChanged());
	}

	void Frames(int32 Count, double DeltaSeconds = 0.0)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			Ui.Frame([this, DeltaSeconds] { bChanged |= Panel.Draw(Classes, DeltaSeconds); });
		}
	}

	bool TakeChanged() { return std::exchange(bChanged, false); }

	const FProject& Get() const { return Panel.GetSettings().Get(); }

	/** The part of the window that a page is in. */
	static const ImGuiWindow* FindPage()
	{
		const std::string Prefix = std::string(ProjectSettingsPanelName) + "/##Page_";
		for (const ImGuiWindow* Window : ImGui::GetCurrentContext()->Windows)
		{
			if (std::string_view(Window->Name).starts_with(Prefix))
			{
				return Window;
			}
		}
		return nullptr;
	}

	/** The id of an item, by the ids it is in, from Seed on. A text that is only a digit stands for the number. */
	static ImGuiID GetId(ImGuiID Seed, std::initializer_list<const char*> Path)
	{
		for (const char* Name : Path)
		{
			if (Name[0] >= '0' && Name[0] <= '9' && Name[1] == '\0')
			{
				const int Number = Name[0] - '0';
				Seed = ImHashData(&Number, sizeof(Number), Seed);
			}
			else
			{
				Seed = ImHashStr(Name, 0, Seed);
			}
		}
		return Seed;
	}

	/** Presses a button, opens a list, or begins to type, as Enter does on the item that the keyboard has chosen. */
	void Activate(ImGuiID Id)
	{
		ImGui::ActivateItemByID(Id);
		Frames(3);
	}

	void ActivateInPage(std::initializer_list<const char*> Path)
	{
		const ImGuiWindow* Page = FindPage();
		REQUIRE(Page != nullptr);
		Activate(GetId(Page->ID, Path));
	}

	/** Chooses a line of the list that is open, whose ids are those in Path. */
	void Choose(std::initializer_list<const char*> Path)
	{
		const ImGuiContext& Context = *ImGui::GetCurrentContext();
		REQUIRE(Context.OpenPopupStack.Size == 1);
		Activate(GetId(Context.OpenPopupStack[0].Window->ID, Path));
		CHECK(Context.OpenPopupStack.Size == 0);
	}

	/** Types over the text that is there. */
	void Type(std::initializer_list<const char*> Path, const char* Text)
	{
		ActivateInPage(Path);
		REQUIRE(ImGui::GetIO().WantTextInput);
		ImGui::GetIO().AddInputCharactersUTF8(Text);
		Frames(2);
	}

	void PressKey(ImGuiKey Key)
	{
		ImGui::GetIO().AddKeyEvent(Key, true);
		Frames(1);
		ImGui::GetIO().AddKeyEvent(Key, false);
		Frames(1);
	}

	void PressCtrlShortcut(ImGuiKey Key)
	{
		// On macOS ImGui swaps Ctrl and Cmd.
		const ImGuiKey Modifier = ImGui::GetIO().ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
		ImGui::GetIO().AddKeyEvent(Modifier, true);
		Frames(1);
		PressKey(Key);
		ImGui::GetIO().AddKeyEvent(Modifier, false);
		Frames(1);
	}

	/** Clicks where the window has nothing. */
	void ClickBeside()
	{
		const ImGuiWindow* Page = FindPage();
		ImGui::GetIO().AddMousePosEvent(Page->Pos.x + Page->Size.x - 20.0f, Page->Pos.y + Page->Size.y - 5.0f);
		Frames(1);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Frames(1);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Frames(2);
	}
};
} // namespace

TEST_CASE("Changed settings are written into the project's file, which keeps all else that is in it")
{
	const FProjectFolder Folder;
	FProjectSettings Settings(Folder.Root);
	CHECK(Settings.GetProblem().empty());
	CHECK(Settings.GetWarnings().size() == 2);
	CHECK(Settings.Get().Name == "Pong");

	std::string Error;
	FProject Wanted = Settings.Get();
	Wanted.Icon = "Textures\\Ball.png";
	Wanted.Window.bFullscreen = true;
	CHECK(Settings.Change(Wanted, Error));
	CHECK(Error.empty());
	CHECK(Settings.Get().Icon == "Textures/Ball.png");
	const FJson Document = Folder.ReadFile();
	CHECK(Document["Icon"] == "Textures/Ball.png");
	CHECK(Document["Author"] == "Someone");
	CHECK(Document["Window"] == *ParseJson(R"({ "Width": "wide", "Height": 600, "Fullscreen": true })"));
	// Still there, and still wrong.
	CHECK(Settings.GetWarnings().size() == 2);

	// What is as it was does not touch the file.
	const std::filesystem::file_time_type Before = std::filesystem::last_write_time(Folder.File);
	std::filesystem::last_write_time(Folder.File, Before - std::chrono::hours(1));
	CHECK(Settings.Change(Settings.Get(), Error));
	CHECK(std::filesystem::last_write_time(Folder.File) < Before);
}

TEST_CASE("Settings that cannot be saved are refused with the reason, and nothing changes")
{
	const FProjectFolder Folder;
	FProjectSettings Settings(Folder.Root);
	const FProject Before = Settings.Get();
	const FJson Document = Folder.ReadFile();
	std::string Error;

	FProject Wanted = Before;
	Wanted.Name = "Other";
	Wanted.StartScene = "../Outside.scene.json";
	CHECK_FALSE(Settings.Change(Wanted, Error));
	CHECK(Error.find("not a path inside the project") != std::string::npos);
	CHECK(Settings.Get() == Before);
	CHECK(Folder.ReadFile() == Document);
	CHECK_FALSE(Settings.CanUndo());

	// A file that became unreadable is left alone: whoever writes it may not be done.
	Folder.WriteFile(FProject::FileName, "{ \"Format\": ");
	Wanted = Before;
	Wanted.Name = "Other";
	CHECK_FALSE(Settings.Change(Wanted, Error));
	CHECK(Error.starts_with("Cannot read Project.json: "));
	CHECK(Settings.Get() == Before);
	Settings.Reload();
	CHECK_FALSE(Settings.GetProblem().empty());
	CHECK(Settings.Get() == FProject{});
}

TEST_CASE("Changes of the settings are undone and redone in the file")
{
	const FProjectFolder Folder;
	FProjectSettings Settings(Folder.Root);
	std::string Error;
	CHECK_FALSE(Settings.Undo(Error));
	CHECK_FALSE(Settings.Redo(Error));
	const FProject First = Settings.Get();
	FProject Second = First;
	Second.Name = "Second";
	FProject Third = Second;
	Third.GameMode.clear();
	REQUIRE(Settings.Change(Second, Error));
	REQUIRE(Settings.Change(Third, Error));
	CHECK_FALSE(Folder.ReadFile().contains("GameMode"));

	CHECK(Settings.Undo(Error));
	CHECK(Settings.Get() == Second);
	CHECK(Folder.ReadProject() == Second);
	CHECK(Settings.Undo(Error));
	CHECK(Folder.ReadProject() == First);
	CHECK_FALSE(Settings.CanUndo());
	CHECK(Folder.ReadFile()["Author"] == "Someone");
	CHECK(Settings.Redo(Error));
	CHECK(Settings.Redo(Error));
	CHECK(Folder.ReadProject() == Third);
	CHECK_FALSE(Settings.CanRedo());

	// A new change leaves nothing to redo.
	REQUIRE(Settings.Undo(Error));
	REQUIRE(Settings.CanRedo());
	REQUIRE(Settings.Change(First, Error));
	CHECK_FALSE(Settings.CanRedo());
	CHECK(Settings.CanUndo());
}

TEST_CASE("What others write into the project's file stays, and is read once they are done")
{
	const FProjectFolder Folder;
	FProjectSettings Settings(Folder.Root);
	std::string Error;
	CHECK_FALSE(Settings.ReloadIfChanged());
	FProject Wanted = Settings.Get();
	Wanted.Name = "Mine";
	REQUIRE(Settings.Change(Wanted, Error));
	// Its own changes are no news.
	CHECK_FALSE(Settings.ReloadIfChanged());
	CHECK_FALSE(Settings.ReloadIfChanged());

	// Changed by hand, and here before that was read: both count, and no step back takes the other's change along.
	FJson Document = Folder.ReadFile();
	Document["GameInstance"] = "Theirs";
	Folder.WriteLater(WriteJson(Document));
	Wanted = Settings.Get();
	Wanted.StartScene = "Main.scene.json";
	REQUIRE(Settings.Change(Wanted, Error));
	CHECK(Settings.Get().GameInstance == "Theirs");
	CHECK(Settings.Get().StartScene == "Main.scene.json");
	CHECK(Folder.ReadProject() == Settings.Get());
	CHECK_FALSE(Settings.CanUndo());

	Document["Name"] = "Theirs";
	Folder.WriteLater(WriteJson(Document));
	// Once it has settled.
	CHECK_FALSE(Settings.ReloadIfChanged());
	CHECK(Settings.ReloadIfChanged());
	CHECK(Settings.Get().Name == "Theirs");
	CHECK(Settings.Get().StartScene.empty());
	CHECK_FALSE(Settings.ReloadIfChanged());
}

TEST_CASE("A project without a file gets one with the first change")
{
	const FProjectFolder Folder;
	std::filesystem::remove(Folder.File);
	FProjectSettings Settings(Folder.Root);
	CHECK(Settings.GetProblem().empty());
	CHECK(Settings.Get() == FProject{});
	FProject Wanted;
	Wanted.Name = "New";
	std::string Error;
	REQUIRE(Settings.Change(Wanted, Error));
	const FProjectLoadResult Loaded = LoadProjectFile(Folder.File);
	REQUIRE(Loaded.bSuccess);
	CHECK(Loaded.Warnings.empty());
	CHECK(Loaded.Project == Wanted);
}

TEST_CASE("The project's files are listed without those that are made, hidden or exported")
{
	const FProjectFolder Folder;
	for (const char* Path : {"Main.scene.json",
							 "Levels/One.SCENE.JSON",
							 "Levels/Notes.txt",
							 "Levels/Saved/Two.scene.json",
							 "Saved/Three.scene.json",
							 ".git/Four.scene.json",
							 "Levels/.Five.scene.json",
							 "Intermediate/Six.scene.json",
							 "Scripts/bin/Seven.scene.json",
							 "Export/Eight.scene.json",
							 "Export/PolygonPounderExport.json"})
	{
		Folder.WriteFile(Path, "{}");
	}
	CHECK(ListProjectFiles(Folder.Root, {".scene.json"}) ==
		  std::vector<std::string>{"Levels/One.SCENE.JSON", "Levels/Saved/Two.scene.json", "Main.scene.json"});
	CHECK(ListProjectFiles(Folder.Root, {".txt", ".psd"}) == std::vector<std::string>{"Levels/Notes.txt"});
	CHECK(ListProjectFiles(Folder.Root / "Nowhere", {".txt"}).empty());
}

TEST_CASE("The Project Settings window saves a text when the user is done typing, and undoes it")
{
	FSettingsDriver Driver(EProjectSettingsPage::Description);
	Driver.Type({"Description", "##Settings", "Name", "##Value"}, "Tennis");
	CHECK(Driver.Get().Name == "Pong");
	CHECK_FALSE(Driver.TakeChanged());
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(Driver.Get().Name == "Tennis");
	CHECK(Driver.TakeChanged());
	CHECK(Driver.Folder.ReadProject().Name == "Tennis");
	CHECK(Driver.Folder.ReadFile()["Author"] == "Someone");

	// A click elsewhere is an end too, and Escape takes back what was typed.
	Driver.Type({"Description", "##Settings", "Name", "##Value"}, "Squash");
	Driver.ClickBeside();
	CHECK(Driver.Folder.ReadProject().Name == "Squash");
	Driver.Type({"Description", "##Settings", "Name", "##Value"}, "Nothing");
	Driver.PressKey(ImGuiKey_Escape);
	CHECK(Driver.Get().Name == "Squash");

	CHECK(Driver.TakeChanged());
	Driver.PressCtrlShortcut(ImGuiKey_Z);
	CHECK(Driver.Folder.ReadProject().Name == "Tennis");
	CHECK(Driver.TakeChanged());
	Driver.PressCtrlShortcut(ImGuiKey_Z);
	CHECK(Driver.Folder.ReadProject().Name == "Pong");
	Driver.PressCtrlShortcut(ImGuiKey_Y);
	CHECK(Driver.Folder.ReadProject().Name == "Tennis");
}

TEST_CASE("The Project Settings window offers the project's scenes and the game's classes")
{
	FSettingsDriver Driver(EProjectSettingsPage::MapsAndModes);
	Driver.Folder.WriteFile("Scenes/Main.scene.json", "{}");
	Driver.ActivateInPage({"Maps & Modes", "##Settings", "StartScene", "##Value"});
	Driver.Choose({"Scenes/Main.scene.json", "Scenes/Main.scene.json"});
	CHECK(Driver.Folder.ReadProject().StartScene == "Scenes/Main.scene.json");
	Driver.ActivateInPage({"Maps & Modes", "##Settings", "LoadingScene", "##Value"});
	Driver.Choose({"Scenes/Main.scene.json", "Scenes/Main.scene.json"});
	CHECK(Driver.Folder.ReadProject().LoadingScene == "Scenes/Main.scene.json");
	Driver.ActivateInPage({"Maps & Modes", "##Settings", "GameInstance", "##Value"});
	Driver.Choose({"GameInstance", "GameInstance"});
	CHECK(Driver.Folder.ReadProject().GameInstance == "GameInstance");
	CHECK(Driver.TakeChanged());

	// None is the first line of each list.
	Driver.ActivateInPage({"Maps & Modes", "##Settings", "GameMode", "##Value"});
	Driver.Choose({"None"});
	CHECK_FALSE(Driver.Folder.ReadFile().contains("GameMode"));
	Driver.ActivateInPage({"Maps & Modes", "##Settings", "GameInstance", "##Value"});
	Driver.Choose({"The engine's"});
	CHECK_FALSE(Driver.Folder.ReadFile().contains("GameInstance"));
}

TEST_CASE("The Project Settings window adds, renames, changes and removes input mappings")
{
	FSettingsDriver Driver(EProjectSettingsPage::Input);
	const auto GetActions = [&Driver] { return Driver.Folder.ReadProject().Input.Actions; };
	const auto GetAxes = [&Driver] { return Driver.Folder.ReadProject().Input.Axes; };
	using FActions = std::vector<FInputActionKey>;
	using FAxes = std::vector<FInputAxisKey>;

	// Another key for Jump, which is beside its first one; chosen from the list of keys under a filter.
	Driver.ActivateInPage({"Input", "Actions", "0", "+"});
	CHECK(GetActions() == FActions{{"Jump", "Space"}, {"Jump", "None"}, {"Fire", "Banana"}});
	Driver.ActivateInPage({"Input", "Actions", "0", "1", "###Key"});
	const ImGuiContext& Context = *ImGui::GetCurrentContext();
	REQUIRE(Context.OpenPopupStack.Size == 1);
	REQUIRE(ImGui::GetIO().WantTextInput);
	ImGui::GetIO().AddInputCharactersUTF8("facebutton_b");
	Driver.Frames(3);
	const ImGuiWindow* List = nullptr;
	for (const ImGuiWindow* Window : Context.Windows)
	{
		if (Window->ParentWindow == Context.OpenPopupStack[0].Window && Window->WasActive)
		{
			List = Window;
		}
	}
	REQUIRE(List != nullptr);
	// Only one key is left in the list.
	CHECK(List->ContentSize.y < ImGui::GetTextLineHeightWithSpacing() * 1.5f);
	Driver.Activate(ImHashStr("Gamepad_FaceButton_Bottom", 0, List->ID));
	CHECK(Context.OpenPopupStack.Size == 0);
	CHECK(GetActions() == FActions{{"Jump", "Space"}, {"Jump", "Gamepad_FaceButton_Bottom"}, {"Fire", "Banana"}});

	// A name is that of all its keys.
	Driver.Type({"Input", "Actions", "0", "##Name"}, "Hop");
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(GetActions() == FActions{{"Hop", "Space"}, {"Hop", "Gamepad_FaceButton_Bottom"}, {"Fire", "Banana"}});
	Driver.ActivateInPage({"Input", "Actions", "0", "0", "X##Remove"});
	CHECK(GetActions() == FActions{{"Hop", "Gamepad_FaceButton_Bottom"}, {"Fire", "Banana"}});
	Driver.ActivateInPage({"Input", "Actions", "1", "X##Remove"});
	CHECK(GetActions() == FActions{{"Hop", "Gamepad_FaceButton_Bottom"}});
	Driver.ActivateInPage({"Input", "Actions", "Add Action"});
	Driver.ActivateInPage({"Input", "Actions", "Add Action"});
	CHECK(GetActions() ==
		  FActions{{"Hop", "Gamepad_FaceButton_Bottom"}, {"NewAction", "None"}, {"NewAction2", "None"}});

	// Without a name it could not be read again.
	Driver.ActivateInPage({"Input", "Actions", "0", "##Name"});
	Driver.PressKey(ImGuiKey_Delete);
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(GetActions()[0].Name == "Hop");

	CHECK(GetAxes() == FAxes{{"Move", "W", 1.0f}, {"Move", "S", -1.0f}});
	Driver.Type({"Input", "Axes", "0", "1", "##Scale"}, "-0.5");
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(GetAxes() == FAxes{{"Move", "W", 1.0f}, {"Move", "S", -0.5f}});
	Driver.ActivateInPage({"Input", "Axes", "Add Axis"});
	CHECK(GetAxes() == FAxes{{"Move", "W", 1.0f}, {"Move", "S", -0.5f}, {"NewAxis", "None", 1.0f}});
}

TEST_CASE("The Project Settings window keeps numbers within their limits and offers those that a setting can be")
{
	FSettingsDriver Driver(EProjectSettingsPage::Window);
	Driver.Type({"Window", "##Settings", "Width", "##Value"}, "99999");
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(Driver.Folder.ReadProject().Window.Width == FProjectWindow::MaxSize);
	Driver.Type({"Window", "##Settings", "Height", "##Value"}, "0");
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(Driver.Folder.ReadProject().Window.Height == 1);
	Driver.ActivateInPage({"Window", "##Settings", "Fullscreen", "##Value"});
	CHECK(Driver.Folder.ReadProject().Window.bFullscreen);

	Driver.Panel.ShowPage(EProjectSettingsPage::Rendering);
	Driver.Frames(2);
	Driver.ActivateInPage({"Rendering", "##Settings", "AntiAliasing", "##Value"});
	Driver.Choose({"8 samples"});
	Driver.ActivateInPage({"Rendering", "##Settings", "ShadowMapSize", "##Value"});
	Driver.Choose({"1024"});
	CHECK(Driver.Folder.ReadProject().Rendering == FProjectRendering{8, 1024});
}

TEST_CASE("The Project Settings window chooses the icon and says what exports leave out")
{
	FSettingsDriver Driver(EProjectSettingsPage::Packaging);
	Driver.Folder.WriteFile("Textures/Ball.PNG", "");
	Driver.ActivateInPage({"Packaging", "##Settings", "Icon", "##Value"});
	Driver.Choose({"Textures/Ball.PNG", "Textures/Ball.PNG"});
	CHECK(Driver.Folder.ReadProject().Icon == "Textures/Ball.PNG");

	Driver.Type({"Packaging", "##Settings", "ExportIgnore", "##New"}, "Drafts\\");
	Driver.PressKey(ImGuiKey_Enter);
	CHECK(Driver.Get().ExportIgnore == std::vector<std::string>{"*.psd", "Drafts"});
	Driver.Type({"Packaging", "##Settings", "ExportIgnore", "1", "##Value"}, "Notes");
	Driver.PressKey(ImGuiKey_Enter);
	Driver.ActivateInPage({"Packaging", "##Settings", "ExportIgnore", "0", "X##Remove"});
	CHECK(Driver.Folder.ReadProject().ExportIgnore == std::vector<std::string>{"Notes"});
}

TEST_CASE("The Project Settings window shows what the file has when it opens, and what others change in it")
{
	FSettingsDriver Driver(EProjectSettingsPage::Description);
	Driver.Folder.WriteLater(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Theirs" })");
	Driver.Frames(1, 1.0);
	CHECK(Driver.Get().Name == "Pong");
	Driver.Frames(1, 1.0);
	CHECK(Driver.Get().Name == "Theirs");
	CHECK(Driver.TakeChanged());

	// While the file cannot be read, the pages have nothing to change.
	Driver.Folder.WriteLater("{");
	Driver.Frames(2, 1.0);
	CHECK_FALSE(Driver.Panel.GetSettings().GetProblem().empty());
	Driver.ActivateInPage({"Description", "##Settings", "Name", "##Value"});
	CHECK_FALSE(ImGui::GetIO().WantTextInput);
	Driver.Folder.WriteLater(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Mended" })");
	Driver.Frames(2, 1.0);
	CHECK(Driver.Get().Name == "Mended");

	// Closed, it draws nothing and looks at nothing until it opens again.
	const ImGuiWindow* Window = ImGui::FindWindowByName(ProjectSettingsPanelName);
	REQUIRE(Window != nullptr);
	CHECK(Driver.TakeChanged());
	Driver.Activate(ImHashStr("#CLOSE", 0, Window->ID));
	CHECK_FALSE(Driver.Panel.IsOpen());
	Driver.Folder.WriteLater(R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Later" })");
	Driver.Frames(3, 1.0);
	CHECK_FALSE(Driver.TakeChanged());
	CHECK_FALSE(Window->Active);
	Driver.Panel.Open();
	Driver.Frames(1);
	CHECK(Driver.Get().Name == "Later");
}
