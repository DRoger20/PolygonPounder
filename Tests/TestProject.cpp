#include <doctest/doctest.h>

#include "Core/Project.h"

#include <filesystem>
#include <fstream>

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

TEST_CASE("A project file names the start scene and the script assemblies")
{
	const FProjectLoadResult Result = LoadProject(Parse(R"({
		"Format": "PolygonPounderProject", "Version": 1, "Name": "Pong",
		"StartScene": "Scenes/Main.scene.json", "ScriptProject": "Scripts\\Pong.Scripts.csproj",
		"ScriptAssemblies": ["Scripts/bin/Pong.Scripts.dll", "./Plugins\\Extra.dll"] })"));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Project.Name == "Pong");
	CHECK(Result.Project.StartScene == "Scenes/Main.scene.json");
	CHECK(Result.Project.ScriptProject == "Scripts/Pong.Scripts.csproj");
	// Paths are stored normalised.
	CHECK(Result.Project.ScriptAssemblies ==
		  std::vector<std::string>{"Scripts/bin/Pong.Scripts.dll", "Plugins/Extra.dll"});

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
}

TEST_CASE("Projects save and load back, and project files are read from disk")
{
	FProject Project;
	Project.Name = "Saved";
	Project.StartScene = "Main.scene.json";
	Project.ScriptProject = "Scripts/Game.csproj";
	Project.ScriptAssemblies = {"A.dll", "Sub/B.dll"};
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
