#include <doctest/doctest.h>

#include "Core/Project.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
FJson Parse(const char* Text)
{
	std::optional<FJson> Document = ParseJson(Text);
	REQUIRE(Document.has_value());
	return *Document;
}

bool HasWarningContaining(const FProjectLoadResult& Result, const char* Text)
{
	for (const std::string& Warning : Result.Warnings)
	{
		if (Warning.find(Text) != std::string::npos)
		{
			return true;
		}
	}
	return false;
}
} // namespace

TEST_CASE("A project file names the start scene, the C++ module and the script assemblies")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({
		"Format": "PolygonPounderProject", "Version": 1, "Name": "Pong",
		"StartScene": "Scenes/Main.scene.json", "LoadingScene": ".\\Scenes/Wait.scene.json",
		"GameModule": "Pong_2", "ScriptProject": "Scripts\\Pong.Scripts.csproj",
		"ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll", "./Plugins\\Extra.dll"] })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Name == "Pong");
	CHECK(Result.Project.StartScene == "Scenes/Main.scene.json");
	CHECK(Result.Project.LoadingScene == "Scenes/Wait.scene.json");
	CHECK(Result.Project.GameModule == "Pong_2");
	CHECK(Result.Project.ScriptProject == "Scripts/Pong.Scripts.csproj");
	// Paths are stored normalised.
	CHECK(Result.Project.ScriptAssemblies ==
		  std::vector<std::string>{"Scripts/bin/Pong.Scripts.dll", "Plugins/Extra.dll"});

	CHECK(Result.Project.Window == FProjectWindow{});

	// Every setting is optional.
	const FProjectLoadResult Minimal = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1 })"));
	REQUIRE(Minimal.bSuccess);
	CHECK(Minimal.Project == FProject{});
}

TEST_CASE("Project files that are not project files fail, with the reason")
{
	for (const char* Text : {R"([1, 2])",
							 R"({ "Version": 1 })",
							 R"({ "Format": "PolygonPounderScene", "Version": 1 })",
							 R"({ "Format": "PolygonPounderProject" })",
							 R"({ "Format": "PolygonPounderProject", "Version": "1" })",
							 R"({ "Format": "PolygonPounderProject", "Version": 99 })",
							 R"({ "Format": "PolygonPounderProject", "Version": 0 })"})
	{
		const FProjectLoadResult Result = LoadProject(Parse(Text));
		CHECK_FALSE(Result.bSuccess);
		CHECK_FALSE(Result.Error.empty());
	}
}

TEST_CASE("Wrong project settings are skipped with a warning that names them")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({
		"Format": "PolygonPounderProject", "Version": 1, "Name": 5,
		"StartScene": "../Outside.scene.json", "LoadingScene": 3,
		"ScriptAssemblies": ["Good.dll", 3, "C:/Absolute.dll", "/root/Absolute.dll"],
		"Colour": "Blue" })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Project.Name.empty());
	CHECK(Result.Project.StartScene.empty());
	CHECK(Result.Project.ScriptAssemblies == std::vector<std::string>{"Good.dll"});
	CHECK(Result.Warnings.size() == 7);
	CHECK(HasWarningContaining(Result, "Name must be a string"));
	CHECK(HasWarningContaining(Result, "LoadingScene must be a path string"));
	CHECK(HasWarningContaining(Result, "StartScene '../Outside.scene.json' is not a path inside the project"));
	CHECK(HasWarningContaining(Result, "ScriptAssemblies[1] must be a path string"));
	CHECK(HasWarningContaining(Result, "ScriptAssemblies[2] 'C:/Absolute.dll'"));
	CHECK(HasWarningContaining(Result, "ScriptAssemblies[3]"));
	CHECK(HasWarningContaining(Result, "Unknown setting 'Colour'"));

	const FProjectLoadResult NotAList =
		LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1, "ScriptAssemblies": "Game.dll" })"));
	REQUIRE(NotAList.bSuccess);
	CHECK(HasWarningContaining(NotAList, "ScriptAssemblies must be a list of paths"));

	// The module names a file and a build target, so it is an identifier.
	for (const char* Module : {R"("../Game")", R"("My Game")", R"("2Game")", R"("")", "7"})
	{
		CAPTURE(Module);
		const FProjectLoadResult BadModule = LoadProject(
			Parse((std::string(R"({ "Format": "PolygonPounderProject", "Version": 1, "GameModule": )") + Module + " }")
					  .c_str()));
		REQUIRE(BadModule.bSuccess);
		CHECK(HasWarningContaining(BadModule, "GameModule must be a name"));
		CHECK(BadModule.Project.GameModule.empty());
	}
}

TEST_CASE("A project file sets up the game's window, and wrong window settings keep their defaults")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Window": { "Title": "Pong!", "Width": 800, "Height": 600, "Fullscreen": true, "Resizable": false } })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Window.Title == "Pong!");
	CHECK(Result.Project.Window.Width == 800);
	CHECK(Result.Project.Window.Height == 600);
	CHECK(Result.Project.Window.bFullscreen);
	CHECK_FALSE(Result.Project.Window.bResizable);

	// Each window setting is optional.
	const FProjectLoadResult Partial =
		LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1, "Window": { "Fullscreen": true } })"));
	REQUIRE(Partial.bSuccess);
	CHECK(Partial.Project.Window.Width == 1280);
	CHECK(Partial.Project.Window.bFullscreen);

	const FProjectLoadResult Wrong = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Window": { "Title": 3, "Width": 0, "Height": 99999, "Fullscreen": "yes", "Resizable": 1, "Vsync": true } })"));
	REQUIRE(Wrong.bSuccess);
	CHECK(Wrong.Project.Window == FProjectWindow{});
	CHECK(Wrong.Warnings.size() == 6);
	CHECK(HasWarningContaining(Wrong, "Window.Title must be a string"));
	CHECK(HasWarningContaining(Wrong, "Window.Width must be a whole number from 1 to 16384"));
	CHECK(HasWarningContaining(Wrong, "Window.Height must be a whole number"));
	CHECK(HasWarningContaining(Wrong, "Window.Fullscreen must be true or false"));
	CHECK(HasWarningContaining(Wrong, "Window.Resizable must be true or false"));
	CHECK(HasWarningContaining(Wrong, "Unknown setting 'Window.Vsync'"));

	const FProjectLoadResult NotAnObject =
		LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1, "Window": [800, 600] })"));
	REQUIRE(NotAnObject.bSuccess);
	CHECK(HasWarningContaining(NotAnObject, "Window must be an object"));
}

TEST_CASE("A project file says how much is done for the image, and wrong settings keep their defaults")
{
	const auto Load = [](const std::string& Rendering)
	{
		return LoadProject(
			Parse((R"({ "Format": "PolygonPounderProject", "Version": 1, "Rendering": )" + Rendering + " }").c_str()));
	};
	const FProjectLoadResult Result = Load(R"({ "AntiAliasing": 8, "ShadowMapSize": 4096 })");
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Rendering.AntiAliasing == 8);
	CHECK(Result.Project.Rendering.ShadowMapSize == 4096);

	// Each is optional, and nothing at all is a choice too.
	const FProjectLoadResult Least = Load(R"({ "AntiAliasing": 1 })");
	CHECK(Least.Warnings.empty());
	CHECK(Least.Project.Rendering.AntiAliasing == 1);
	CHECK(Least.Project.Rendering.ShadowMapSize == 2048);
	CHECK(Load(R"({ "ShadowMapSize": 0 })").Project.Rendering.ShadowMapSize == 0);

	for (const char* const Wrong : {R"({ "AntiAliasing": 3, "ShadowMapSize": -1, "Bloom": true })",
									R"({ "AntiAliasing": 16, "ShadowMapSize": 8193, "Bloom": 1 })",
									R"({ "AntiAliasing": "4", "ShadowMapSize": 10.5, "Bloom": null })"})
	{
		CAPTURE(Wrong);
		const FProjectLoadResult WrongResult = Load(Wrong);
		REQUIRE(WrongResult.bSuccess);
		CHECK(WrongResult.Project.Rendering == FProjectRendering{});
		CHECK(WrongResult.Warnings.size() == 3);
		CHECK(HasWarningContaining(WrongResult, "Rendering.AntiAliasing must be 1, 2, 4 or 8"));
		CHECK(HasWarningContaining(WrongResult, "Rendering.ShadowMapSize must be a whole number from 0 to 8192"));
		CHECK(HasWarningContaining(WrongResult, "Unknown setting 'Rendering.Bloom'"));
	}
	CHECK(HasWarningContaining(Load("4"), "Rendering must be an object"));
}

TEST_CASE("A project file names the game's icon and what exports leave out")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Icon": "Textures\\Ball.png", "ExportIgnore": ["*.psd", "Textures\\Drafts", "Notes/"] })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Icon == "Textures/Ball.png");
	CHECK(Result.Project.ExportIgnore == std::vector<std::string>{"*.psd", "Textures/Drafts", "Notes"});
	CHECK(LoadProject(SaveProject(Result.Project)).Project == Result.Project);
	CHECK_FALSE(SaveProject(FProject{}).contains("Icon"));
	CHECK_FALSE(SaveProject(FProject{}).contains("ExportIgnore"));

	const FProjectLoadResult Wrong = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Icon": "../Ball.png", "ExportIgnore": ["Good", 7, "", "/"] })"));
	REQUIRE(Wrong.bSuccess);
	CHECK(Wrong.Project.Icon.empty());
	CHECK(Wrong.Project.ExportIgnore == std::vector<std::string>{"Good"});
	CHECK(Wrong.Warnings.size() == 4);
	CHECK(HasWarningContaining(Wrong, "Icon '../Ball.png' is not a path inside the project"));
	CHECK(HasWarningContaining(Wrong, "ExportIgnore[1]"));
	CHECK(HasWarningContaining(Wrong, "ExportIgnore[3]"));

	const FProjectLoadResult NotAList =
		LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1, "ExportIgnore": "*.psd" })"));
	CHECK(HasWarningContaining(NotAList, "ExportIgnore must be a list"));
}

TEST_CASE("A project file names the game mode and the input mappings, and wrong ones are left out")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"GameMode": "ShooterGameMode", "GameInstance": "ShooterGameInstance",
		"Input": {
			"Actions": [ { "Name": "Jump", "Key": "Space" }, { "Name": "Fire", "Key": "LeftMouseButton" } ],
			"Axes": [ { "Name": "MoveForward", "Key": "W" }, { "Name": "Turn", "Key": "MouseX", "Scale": 0.25 } ] } })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.GameMode == "ShooterGameMode");
	CHECK(Result.Project.GameInstance == "ShooterGameInstance");
	CHECK(Result.Project.Input.Actions == std::vector<FInputActionKey>{{"Jump", "Space"}, {"Fire", "LeftMouseButton"}});
	CHECK(Result.Project.Input.Axes ==
		  std::vector<FInputAxisKey>{{"MoveForward", "W", 1.0f}, {"Turn", "MouseX", 0.25f}});

	for (const char* GameMode : {R"("AGame Mode")", R"("")", "3", R"("../Mode")"})
	{
		CAPTURE(GameMode);
		const FProjectLoadResult Bad = LoadProject(
			Parse((std::string(R"({ "Format": "PolygonPounderProject", "Version": 1, "GameMode": )") + GameMode + " }")
					  .c_str()));
		REQUIRE(Bad.bSuccess);
		CHECK(HasWarningContaining(Bad, "GameMode must be the name of a C++ class"));
		CHECK(Bad.Project.GameMode.empty());
		const FProjectLoadResult BadInstance = LoadProject(Parse(
			(std::string(R"({ "Format": "PolygonPounderProject", "Version": 1, "GameInstance": )") + GameMode + " }")
				.c_str()));
		REQUIRE(BadInstance.bSuccess);
		CHECK(HasWarningContaining(BadInstance, "GameInstance must be the name of a C++ class"));
		CHECK(BadInstance.Project.GameInstance.empty());
	}

	const FProjectLoadResult Wrong = LoadProject(Parse(R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Input": {
			"Actions": [ { "Name": "Jump" }, 5, { "Name": "Fire", "Key": "F", "Scale": 2 } ],
			"Axes": [ { "Name": "", "Key": "W" }, { "Name": "Turn", "Key": "MouseX", "Scale": "fast" } ],
			"Combos": [] } })"));
	REQUIRE(Wrong.bSuccess);
	// An entry with a name and a key stays. Keys are not checked here: the game says which it does not know.
	CHECK(Wrong.Project.Input.Actions == std::vector<FInputActionKey>{{"Fire", "F"}});
	CHECK(Wrong.Project.Input.Axes == std::vector<FInputAxisKey>{{"Turn", "MouseX", 1.0f}});
	CHECK(Wrong.Warnings.size() == 6);
	CHECK(HasWarningContaining(Wrong, "Input.Actions[0].Key must be a string that is not empty"));
	CHECK(HasWarningContaining(Wrong, "Input.Actions[1] must be an object"));
	CHECK(HasWarningContaining(Wrong, "Unknown setting 'Input.Actions[2].Scale'"));
	CHECK(HasWarningContaining(Wrong, "Input.Axes[0].Name must be a string that is not empty"));
	CHECK(HasWarningContaining(Wrong, "Input.Axes[1].Scale must be a number"));
	CHECK(HasWarningContaining(Wrong, "Unknown setting 'Input.Combos'"));

	for (const char* Input : {R"([])", R"({ "Actions": {} })"})
	{
		CAPTURE(Input);
		const FProjectLoadResult Bad = LoadProject(Parse(
			(std::string(R"({ "Format": "PolygonPounderProject", "Version": 1, "Input": )") + Input + " }").c_str()));
		REQUIRE(Bad.bSuccess);
		CHECK(Bad.Warnings.size() == 1);
		CHECK(Bad.Project.Input == FProjectInput{});
	}
}

TEST_CASE("Changes of a project leave the rest of its document as it was written")
{
	FJson Document = Parse(R"({ "Format": "PolygonPounderProject", "Comment": "By hand", "Version": 1,
		"Window": { "Width": "wide", "Height": 600, "Title": "Old", "Corner": 3 },
		"Input": { "Actions": [ { "Name": "Jump", "Key": "Space" }, "Fire" ], "Gestures": [] },
		"Rendering": 7, "Name": "Pong", "GameMode": "PongGameMode" })");
	const FJson Original = Document;
	const FProject Before = LoadProject(Document).Project;

	// Nothing for no change.
	ApplyProjectChanges(Document, Before, Before);
	CHECK(WriteJson(Document) == WriteJson(Original));

	FProject After = Before;
	After.Name = "Tennis";
	After.GameMode.clear();
	After.StartScene = "Main.scene.json";
	After.Window.Title.clear();
	After.Window.bResizable = false;
	After.Rendering.AntiAliasing = 8;
	After.Input.Axes = {{"Move", "W", 0.5f}};
	ApplyProjectChanges(Document, Before, After);
	// In the order it had, with what is new at the end.
	CHECK(WriteJson(Document) == WriteJson(Parse(R"({ "Format": "PolygonPounderProject", "Comment": "By hand",
		"Version": 1, "Window": { "Width": "wide", "Height": 600, "Corner": 3, "Resizable": false },
		"Input": { "Actions": [ { "Name": "Jump", "Key": "Space" }, "Fire" ], "Gestures": [],
			"Axes": [ { "Name": "Move", "Key": "W", "Scale": 0.5 } ] },
		"Rendering": { "AntiAliasing": 8 }, "Name": "Tennis", "StartScene": "Main.scene.json" })")));
	CHECK(LoadProject(Document).Project == After);

	// A list is written anew, without what was wrong in it.
	FProject Last = After;
	Last.Input.Actions.push_back({"Serve", "Enter"});
	ApplyProjectChanges(Document, After, Last);
	CHECK(Document["Input"]["Actions"] ==
		  Parse(R"([ { "Name": "Jump", "Key": "Space" }, { "Name": "Serve", "Key": "Enter" } ])"));

	// What the document has got since Before stays.
	Document["Icon"] = "Ball.png";
	ApplyProjectChanges(Document, Last, Before);
	FProject Expected = Before;
	Expected.Icon = "Ball.png";
	CHECK(LoadProject(Document).Project == Expected);

	// From an empty document, everything that is not a default.
	FJson Empty = SaveProject(FProject{});
	ApplyProjectChanges(Empty, FProject{}, After);
	CHECK(LoadProject(Empty).Project == After);
}

TEST_CASE("Projects save and load back, and project files are read from disk")
{
	FProject Project;
	Project.Name = "Saved";
	Project.StartScene = "Main.scene.json";
	CHECK_FALSE(SaveProject(Project).contains("GameModule"));
	CHECK_FALSE(SaveProject(Project).contains("LoadingScene"));
	Project.LoadingScene = "Wait.scene.json";
	Project.GameModule = "Saved";
	Project.ScriptProject = "Scripts/Game.csproj";
	Project.ScriptAssemblies = {"A.dll", "Sub/B.dll"};
	// The default window is left out of the file.
	CHECK_FALSE(SaveProject(Project).contains("Window"));
	Project.Window.Title = "Saved Game";
	Project.Window.Width = 640;
	Project.Window.bFullscreen = true;
	CHECK_FALSE(SaveProject(Project).contains("Rendering"));
	Project.Rendering.AntiAliasing = 2;
	Project.Rendering.ShadowMapSize = 1024;
	CHECK_FALSE(SaveProject(Project).contains("GameMode"));
	CHECK_FALSE(SaveProject(Project).contains("GameInstance"));
	CHECK_FALSE(SaveProject(Project).contains("Input"));
	Project.GameMode = "SavedGameMode";
	Project.GameInstance = "SavedGameInstance";
	Project.Input.Actions = {{"Jump", "Space"}};
	Project.Input.Axes = {{"LookUp", "MouseY", -0.5f}};
	const FProjectLoadResult Loaded = LoadProject(SaveProject(Project));
	REQUIRE(Loaded.bSuccess);
	CHECK(Loaded.Warnings.empty());
	CHECK(Loaded.Project == Project);

	const std::filesystem::path File = std::filesystem::temp_directory_path() / "pp_test_project.json";
	REQUIRE(SaveJsonFile(File, SaveProject(Project)));
	const FProjectLoadResult FromFile = LoadProjectFile(File);
	REQUIRE(FromFile.bSuccess);
	CHECK(FromFile.Project == Project);
	std::filesystem::remove(File);

	const FProjectLoadResult Missing = LoadProjectFile(std::filesystem::temp_directory_path() / "pp_no_project.json");
	CHECK_FALSE(Missing.bSuccess);
	CHECK_FALSE(Missing.Error.empty());
}
