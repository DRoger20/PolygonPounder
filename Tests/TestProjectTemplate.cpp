#include <doctest/doctest.h>

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Json.h"
#include "Core/ProjectTemplate.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Gameplay/PlayerInput.h"

#include <glm/gtc/quaternion.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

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

TEST_CASE("Project names must be PascalCase identifiers that can name the game's code")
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
	CHECK(Contains(CheckProjectName("Gameplay"), "already use"));
}

namespace
{
/**
 * Loads a template's start scene and checks what all of them have: a view of a cube on solid ground, from a Player
 * Start (C++, upright, as pawns start) or a camera (C#).
 */
FEntity CheckStartScene(const std::filesystem::path& Root, const FProject& Project, FScene& Scene)
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Root);
	Assets.Register(EAssetType::Mesh, "builtin:Cube", 12);
	const FSceneLoadResult Loaded = FSceneSerializer(Types, &Assets).LoadFromFile(Scene, Root / Project.StartScene);
	REQUIRE(Loaded.bSuccess);
	CHECK(Loaded.Warnings.empty());
	REQUIRE(Loaded.Roots.size() == 4);
	const FRegistry& Registry = Scene.GetRegistry();
	const FEntity View = Loaded.Roots[0];
	const FEntity Ground = Loaded.Roots[2];
	const FEntity Cube = Loaded.Roots[3];
	const bool bFromPlayerStart = !Project.GameMode.empty();
	if (bFromPlayerStart)
	{
		CHECK(Registry.GetComponent<FNameComponent>(View).Name == "Player Start");
		REQUIRE(Registry.HasComponent<FActorClassComponent>(View));
		CHECK(Registry.GetComponent<FActorClassComponent>(View).Classes ==
			  std::vector<FScriptEntry>{FScriptEntry{"PlayerStart", {}}});
		CHECK_FALSE(Registry.HasComponent<FCameraComponent>(View));
	}
	else
	{
		CHECK(Registry.GetComponent<FNameComponent>(View).Name == "Camera");
		CHECK(Registry.HasComponent<FCameraComponent>(View));
	}
	CHECK(Registry.HasComponent<FDirectionalLightComponent>(Loaded.Roots[1]));
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Ground).MeshId == 12);
	CHECK(Registry.HasComponent<FColliderComponent>(Ground));
	// The ground's top is at the height zero, where the cube stands.
	const FTransformComponent& GroundTransform = Registry.GetComponent<FTransformComponent>(Ground);
	CHECK(GroundTransform.Position.y + GroundTransform.Scale.y * 0.5f == doctest::Approx(0.0f));
	CHECK(Registry.GetComponent<FNameComponent>(Cube).Name == "Cube");
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Cube).MeshId == 12);
	CHECK(Registry.GetComponent<FTransformComponent>(Cube).Position.y == doctest::Approx(0.5f));

	const FTransformComponent& ViewTransform = Registry.GetComponent<FTransformComponent>(View);
	const glm::vec3 Forward = ViewTransform.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
	glm::vec3 ToCube = Registry.GetComponent<FTransformComponent>(Cube).Position - ViewTransform.Position;
	if (bFromPlayerStart)
	{
		// Above the ground and facing the cube, level: the pawn takes only the start's yaw.
		CHECK(ViewTransform.Position.y > 1.0f);
		CHECK(Forward.y == doctest::Approx(0.0f));
		ToCube.y = 0.0f;
	}
	CHECK(glm::dot(Forward, glm::normalize(ToCube)) > 0.99f);
	return Cube;
}

/** Checks what every file a template writes has. */
void CheckFiles(const std::filesystem::path& Root, const std::vector<std::string>& Files)
{
	for (const std::string& File : Files)
	{
		const std::string Text = ReadText(Root / File);
		CHECK_MESSAGE(!Text.empty(), File);
		CHECK_MESSAGE(!Contains(Text, "{Name}"), File);
		CHECK_MESSAGE(Text.back() == '\n', File);
	}
}
} // namespace

TEST_CASE("The project template writes a C++ project whose files load without warnings")
{
	FTempFolder Folder("pp_template_project");
	const FProjectTemplateResult Result = CreateProjectFromTemplate(Folder.Path, "BlockGame");
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.Files == std::vector<std::string>{"CMakeLists.txt",
												   "Source/BlockGameGameModeBase.h",
												   "Source/BlockGameGameModeBase.cpp",
												   "Source/Spinner.h",
												   "Source/Spinner.cpp",
												   "Project.json",
												   "Scenes/Main.scene.json",
												   ".gitignore"});
	CheckFiles(Folder.Path, Result.Files);

	const FProjectLoadResult Project = LoadProjectFile(Folder.Path / FProject::FileName);
	REQUIRE(Project.bSuccess);
	CHECK(Project.Warnings.empty());
	CHECK(Project.Project == Result.Project);
	CHECK(Project.Project.Name == "BlockGame");
	CHECK(Project.Project.StartScene == "Scenes/Main.scene.json");
	CHECK(Project.Project.GameModule == "BlockGame");
	CHECK(Project.Project.ScriptProject.empty());
	CHECK(Project.Project.ScriptAssemblies.empty());
	// Input mappings with Unreal's usual names, every key of them known.
	CHECK(Project.Project.Input.Actions ==
		  std::vector<FInputActionKey>{{"Jump", "Space"}, {"Jump", "Gamepad_FaceButton_Bottom"}});
	CHECK(Project.Project.Input.Axes.size() == 10);
	FPlayerInput Mappings;
	std::vector<std::string> KeyWarnings;
	Mappings.AddMappings(Project.Project.Input, KeyWarnings);
	CHECK(KeyWarnings.empty());
	CHECK(Project.Project.GameMode == "BlockGameGameModeBase");

	FScene Scene;
	const FEntity Cube = CheckStartScene(Folder.Path, Project.Project, Scene);
	const FRegistry& Registry = Scene.GetRegistry();
	CHECK_FALSE(Registry.HasComponent<FScriptComponent>(Cube));
	REQUIRE(Registry.HasComponent<FActorClassComponent>(Cube));
	REQUIRE(Registry.GetComponent<FActorClassComponent>(Cube).Classes.size() == 1);
	CHECK(Registry.GetComponent<FActorClassComponent>(Cube).Classes[0].ClassName == "Spinner");

	const std::string CMake = ReadText(Folder.Path / "CMakeLists.txt");
	CHECK(Contains(CMake, "project(BlockGame LANGUAGES CXX)"));
	CHECK(Contains(CMake, "PP_AddGameModule(BlockGame SOURCE_DIR Source)"));
	CHECK(Contains(CMake, "include(\"${PP_ENGINE}\")"));
	const std::string Header = ReadText(Folder.Path / "Source/Spinner.h");
	CHECK(Contains(Header, "#include \"Spinner.generated.h\""));
	CHECK(Contains(Header, "class ASpinner : public AActor"));
	CHECK(Contains(ReadText(Folder.Path / "Source/Spinner.cpp"), "void ASpinner::Tick(float DeltaSeconds)"));
	const std::string GameModeHeader = ReadText(Folder.Path / "Source/BlockGameGameModeBase.h");
	CHECK(Contains(GameModeHeader, "#include \"BlockGameGameModeBase.generated.h\""));
	CHECK(Contains(GameModeHeader, "class ABlockGameGameModeBase : public AGameModeBase"));
	CHECK(Contains(ReadText(Folder.Path / "Source/BlockGameGameModeBase.cpp"),
				   "DefaultPawnClass = ADefaultPawn::StaticClass();"));
	const std::string GitIgnore = ReadText(Folder.Path / ".gitignore");
	CHECK(Contains(GitIgnore, "Binaries/"));
	CHECK(Contains(GitIgnore, "Intermediate/"));
	CHECK(Contains(GitIgnore, "Export/"));
	CHECK(Contains(GitIgnore, "Saved/"));
	CHECK_FALSE(Contains(GitIgnore, "Scripts/"));
}

TEST_CASE("The project template writes a C# project whose files load without warnings")
{
	FTempFolder Folder("pp_template_csharp");
	const FProjectTemplateResult Result = CreateProjectFromTemplate(Folder.Path, "BlockGame", EProjectLanguage::CSharp);
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.Files == std::vector<std::string>{"Scripts/BlockGame.Scripts.csproj",
												   "Scripts/Spin.cs",
												   "Project.json",
												   "Scenes/Main.scene.json",
												   ".gitignore"});
	CheckFiles(Folder.Path, Result.Files);

	const FProjectLoadResult Project = LoadProjectFile(Folder.Path / FProject::FileName);
	REQUIRE(Project.bSuccess);
	CHECK(Project.Warnings.empty());
	CHECK(Project.Project == Result.Project);
	CHECK(Project.Project.GameModule.empty());
	CHECK(Project.Project.ScriptProject == "Scripts/BlockGame.Scripts.csproj");
	CHECK(Project.Project.ScriptAssemblies == std::vector<std::string>{"Scripts/bin/BlockGame.Scripts.dll"});

	FScene Scene;
	const FEntity Cube = CheckStartScene(Folder.Path, Project.Project, Scene);
	const FRegistry& Registry = Scene.GetRegistry();
	CHECK_FALSE(Registry.HasComponent<FActorClassComponent>(Cube));
	REQUIRE(Registry.GetComponent<FScriptComponent>(Cube).Scripts.size() == 1);
	CHECK(Registry.GetComponent<FScriptComponent>(Cube).Scripts[0].ClassName == "BlockGame.Spin");

	const std::string ScriptProject = ReadText(Folder.Path / Project.Project.ScriptProject);
	CHECK(Contains(ScriptProject, "<AssemblyName>BlockGame.Scripts</AssemblyName>"));
	CHECK(Contains(ScriptProject, "<HintPath>$(PPEngineAssembly)</HintPath>"));
	CHECK(Contains(ScriptProject, ScriptEngineAssemblyProperty));
	CHECK(Contains(ReadText(Folder.Path / "Scripts/Spin.cs"), "namespace BlockGame;"));
	const std::string GitIgnore = ReadText(Folder.Path / ".gitignore");
	CHECK(Contains(GitIgnore, "Scripts/bin/"));
	CHECK(Contains(GitIgnore, "Intermediate/"));
	CHECK(Contains(GitIgnore, "Export/"));
	CHECK(Contains(GitIgnore, "Saved/"));
	CHECK_FALSE(Contains(GitIgnore, "Binaries/"));
}

TEST_CASE("A project gets C++ code once, without losing its other settings")
{
	FTempFolder Folder("pp_template_add_module");
	REQUIRE(CreateProjectFromTemplate(Folder.Path, "BlockGame", EProjectLanguage::CSharp).bSuccess);
	std::string Module;
	CHECK(AddGameModuleToProject(Folder.Path, Module).empty());
	CHECK(Module == "BlockGame");
	const FProjectLoadResult Project = LoadProjectFile(Folder.Path / FProject::FileName);
	REQUIRE(Project.bSuccess);
	CHECK(Project.Warnings.empty());
	CHECK(Project.Project.GameModule == "BlockGame");
	CHECK(Project.Project.ScriptProject == "Scripts/BlockGame.Scripts.csproj");
	CHECK(Contains(ReadText(Folder.Path / "CMakeLists.txt"), "PP_AddGameModule(BlockGame SOURCE_DIR Source)"));
	const std::string GitIgnore = ReadText(Folder.Path / ".gitignore");
	CHECK(Contains(GitIgnore, "Scripts/bin/"));
	CHECK(Contains(GitIgnore, "Intermediate/"));

	// Not twice; and a CMakeLists.txt there is stays.
	Module.clear();
	CHECK(Contains(AddGameModuleToProject(Folder.Path, Module), "has C++ code already"));
	CHECK(Module.empty());

	FTempFolder Other("pp_template_add_module_other");
	std::filesystem::create_directories(Other.Path);
	CHECK(Contains(AddGameModuleToProject(Other.Path, Module), "Cannot read Project.json"));
	std::ofstream(Other.Path / FProject::FileName) << R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Name": "my game" })";
	CHECK(Contains(AddGameModuleToProject(Other.Path, Module), "Name in Project.json cannot be used"));
	std::ofstream(Other.Path / FProject::FileName, std::ios::trunc) << R"({ "Format": "PolygonPounderProject",
		"Version": 1, "Name": "Mine", "Custom": 5 })";
	std::ofstream(Other.Path / "CMakeLists.txt", std::ios::binary) << "# My own\n";
	CHECK(AddGameModuleToProject(Other.Path, Module).empty());
	CHECK(ReadText(Other.Path / "CMakeLists.txt") == "# My own\n");
	CHECK_FALSE(std::filesystem::exists(Other.Path / ".gitignore"));
	// Settings the engine does not know stay in the file too.
	const std::optional<FJson> Document = LoadJsonFile(Other.Path / FProject::FileName);
	REQUIRE(Document.has_value());
	CHECK((*Document)["Custom"] == 5);
	CHECK((*Document)["GameModule"] == "Mine");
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
