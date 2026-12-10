#include <doctest/doctest.h>

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/ProjectTemplate.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
/** A folder under the temporary directory that is removed before and after the test. */
struct FTempFolder
{
	std::filesystem::path Path;

	explicit FTempFolder(const char* Name) : Path(std::filesystem::temp_directory_path() / Name)
	{
		std::filesystem::remove_all(Path);
	}
	~FTempFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}
	FTempFolder(const FTempFolder&) = delete;
	FTempFolder& operator=(const FTempFolder&) = delete;
};

std::string ReadText(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	std::ostringstream Text;
	Text << Stream.rdbuf();
	return Text.str();
}

bool Contains(const std::string& Text, const char* Part)
{
	return Text.find(Part) != std::string::npos;
}
} // namespace

TEST_CASE("Project names must be PascalCase identifiers that scripts can use as their namespace")
{
	CHECK(CheckProjectName("BlockGame").empty());
	CHECK(CheckProjectName("My_Game2").empty());
	CHECK(CheckProjectName("A").empty());
	CHECK(CheckProjectName(std::string(64, 'X')).empty());

	CHECK(Contains(CheckProjectName(""), "needs a name"));
	CHECK(Contains(CheckProjectName(std::string(65, 'X')), "at most 64"));
	CHECK(Contains(CheckProjectName("tetris"), "PascalCase"));
	CHECK(Contains(CheckProjectName("9Lives"), "PascalCase"));
	CHECK(Contains(CheckProjectName("My Game"), "PascalCase"));
	CHECK(Contains(CheckProjectName("My-Game"), "PascalCase"));
	CHECK(Contains(CheckProjectName("T\xC3\xA9tris"), "PascalCase"));
	CHECK(Contains(CheckProjectName("System"), "already use"));
	CHECK(Contains(CheckProjectName("PolygonPounder"), "already use"));
}

TEST_CASE("The project template writes a project whose files load without warnings")
{
	FTempFolder Folder("pp_template_project");
	const FProjectTemplateResult Result = CreateProjectFromTemplate(Folder.Path, "BlockGame");
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.Files == std::vector<std::string>{"Project.json",
												   "Scenes/Main.scene.json",
												   "Scripts/BlockGame.Scripts.csproj",
												   "Scripts/Spin.cs",
												   ".gitignore"});
	for (const std::string& File : Result.Files)
	{
		const std::string Text = ReadText(Folder.Path / File);
		CHECK_MESSAGE(!Text.empty(), File);
		CHECK_MESSAGE(!Contains(Text, "{Name}"), File);
		CHECK_MESSAGE(Text.back() == '\n', File);
	}

	const FProjectLoadResult Project = LoadProjectFile(Folder.Path / FProject::FileName);
	REQUIRE(Project.bSuccess);
	CHECK(Project.Warnings.empty());
	CHECK(Project.Project == Result.Project);
	CHECK(Project.Project.Name == "BlockGame");
	CHECK(Project.Project.StartScene == "Scenes/Main.scene.json");
	CHECK(Project.Project.ScriptProject == "Scripts/BlockGame.Scripts.csproj");
	CHECK(Project.Project.ScriptAssemblies == std::vector<std::string>{"Scripts/bin/BlockGame.Scripts.dll"});

	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Folder.Path);
	Assets.Register(EAssetType::Mesh, "builtin:Plane", 11);
	Assets.Register(EAssetType::Mesh, "builtin:Cube", 12);
	FScene Scene;
	const FSceneLoadResult Loaded =
		FSceneSerializer(Types, &Assets).LoadFromFile(Scene, Folder.Path / Project.Project.StartScene);
	REQUIRE(Loaded.bSuccess);
	CHECK(Loaded.Warnings.empty());
	REQUIRE(Loaded.Roots.size() == 4);
	const FRegistry& Registry = Scene.GetRegistry();
	const FEntity Camera = Loaded.Roots[0];
	const FEntity Cube = Loaded.Roots[3];
	CHECK(Registry.GetComponent<FNameComponent>(Camera).Name == "Camera");
	CHECK(Registry.HasComponent<FCameraComponent>(Camera));
	CHECK(Registry.HasComponent<FDirectionalLightComponent>(Loaded.Roots[1]));
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Loaded.Roots[2]).MeshId == 11);
	CHECK(Registry.GetComponent<FNameComponent>(Cube).Name == "Cube");
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Cube).MeshId == 12);
	REQUIRE(Registry.GetComponent<FScriptComponent>(Cube).Scripts.size() == 1);
	CHECK(Registry.GetComponent<FScriptComponent>(Cube).Scripts[0].ClassName == "BlockGame.Spin");

	// The camera looks at the cube.
	const FTransformComponent& CameraTransform = Registry.GetComponent<FTransformComponent>(Camera);
	const glm::vec3 Forward = CameraTransform.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
	const glm::vec3 ToCube =
		glm::normalize(Registry.GetComponent<FTransformComponent>(Cube).Position - CameraTransform.Position);
	CHECK(glm::dot(Forward, ToCube) > 0.99f);

	const std::string ScriptProject = ReadText(Folder.Path / Project.Project.ScriptProject);
	CHECK(Contains(ScriptProject, "<AssemblyName>BlockGame.Scripts</AssemblyName>"));
	CHECK(Contains(ScriptProject, "<HintPath>$(PPEngineAssembly)</HintPath>"));
	CHECK(Contains(ScriptProject, ScriptEngineAssemblyProperty));
	CHECK(Contains(ReadText(Folder.Path / "Scripts/Spin.cs"), "namespace BlockGame;"));
	CHECK(Contains(ReadText(Folder.Path / ".gitignore"), "Scripts/bin/"));
	CHECK(Contains(ReadText(Folder.Path / ".gitignore"), "Export/"));
}

TEST_CASE("The project template only writes into a new or empty folder")
{
	FTempFolder Folder("pp_template_refused");
	std::filesystem::create_directories(Folder.Path);
	// A new folder and an empty one are fine.
	CHECK(CreateProjectFromTemplate(Folder.Path / "New", "Game").bSuccess);
	std::filesystem::create_directories(Folder.Path / "AlsoEmpty");
	CHECK(CreateProjectFromTemplate(Folder.Path / "AlsoEmpty", "Game").bSuccess);

	// A used folder, a file and a bad name are refused, and nothing is written.
	std::ofstream(Folder.Path / "Used.txt") << "x";
	FProjectTemplateResult Result = CreateProjectFromTemplate(Folder.Path, "Game");
	CHECK_FALSE(Result.bSuccess);
	CHECK(Contains(Result.Error, "new or empty"));
	CHECK_FALSE(std::filesystem::exists(Folder.Path / FProject::FileName));

	Result = CreateProjectFromTemplate(Folder.Path / "Used.txt", "Game");
	CHECK_FALSE(Result.bSuccess);
	CHECK(Contains(Result.Error, "in a file"));

	Result = CreateProjectFromTemplate(Folder.Path / "Bad", "bad name");
	CHECK_FALSE(Result.bSuccess);
	CHECK(Contains(Result.Error, "PascalCase"));
	CHECK(Result.Files.empty());
	CHECK_FALSE(std::filesystem::exists(Folder.Path / "Bad"));
}
