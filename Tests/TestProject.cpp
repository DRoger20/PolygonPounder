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
		"StartScene": "Scenes/Main.scene.json", "GameModule": "Pong_2", "ScriptProject": "Scripts\\Pong.Scripts.csproj",
		"ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll", "./Plugins\\Extra.dll"] })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Name == "Pong");
	CHECK(Result.Project.StartScene == "Scenes/Main.scene.json");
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
		"StartScene": "../Outside.scene.json",
		"ScriptAssemblies": ["Good.dll", 3, "C:/Absolute.dll", "/root/Absolute.dll"],
		"Colour": "Blue" })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Project.Name.empty());
	CHECK(Result.Project.StartScene.empty());
	CHECK(Result.Project.ScriptAssemblies == std::vector<std::string>{"Good.dll"});
	CHECK(Result.Warnings.size() == 6);
	CHECK(HasWarningContaining(Result, "Name must be a string"));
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

TEST_CASE("Projects save and load back, and project files are read from disk")
{
	FProject Project;
	Project.Name = "Saved";
	Project.StartScene = "Main.scene.json";
	CHECK_FALSE(SaveProject(Project).contains("GameModule"));
	Project.GameModule = "Saved";
	Project.ScriptProject = "Scripts/Game.csproj";
	Project.ScriptAssemblies = {"A.dll", "Sub/B.dll"};
	// The default window is left out of the file.
	CHECK_FALSE(SaveProject(Project).contains("Window"));
	Project.Window.Title = "Saved Game";
	Project.Window.Width = 640;
	Project.Window.bFullscreen = true;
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
