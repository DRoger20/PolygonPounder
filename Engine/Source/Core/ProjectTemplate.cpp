#include "Core/ProjectTemplate.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/PathUtf8.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <fstream>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
constexpr size_t MaxProjectNameLength = 64;
constexpr const char* StartScene = "Scenes/Main.scene.json";
constexpr const char* GameCMakeFile = "CMakeLists.txt";
// The id of the built-in mesh, only meaningful while the start scene is written.
constexpr uint32 CubeMeshId = 1;

bool IsUpper(char Character)
{
	return Character >= 'A' && Character <= 'Z';
}

bool IsIdentifierCharacter(char Character)
{
	return IsUpper(Character) || (Character >= 'a' && Character <= 'z') || (Character >= '0' && Character <= '9') ||
		   Character == '_';
}

/** Replaces every "{Name}" in Text with Name. */
std::string Expand(std::string_view Text, std::string_view Name)
{
	constexpr std::string_view Placeholder = "{Name}";
	std::string Result;
	size_t Start = 0;
	for (size_t Found = Text.find(Placeholder); Found != std::string_view::npos; Found = Text.find(Placeholder, Start))
	{
		Result.append(Text.substr(Start, Found - Start));
		Result.append(Name);
		Start = Found + Placeholder.size();
	}
	Result.append(Text.substr(Start));
	return Result;
}

constexpr std::string_view ScriptProjectText = R"(<Project Sdk="Microsoft.NET.Sdk">

  <!--
    The game's C# scripts. The editor builds this project (Compile, Ctrl+B) and loads bin/{Name}.Scripts.dll.
    The engine's PolygonPounder.Scripting.dll is referenced, not copied: the engine provides it at run time. Its path
    comes from the PPEngineAssembly property, which the editor passes; to build elsewhere, pass
    -p:PPEngineAssembly=<the editor's folder>/Managed/PolygonPounder.Scripting.dll.
  -->

  <PropertyGroup>
    <TargetFramework>net10.0</TargetFramework>
    <RootNamespace>{Name}</RootNamespace>
    <AssemblyName>{Name}.Scripts</AssemblyName>
    <Nullable>enable</Nullable>
    <ImplicitUsings>disable</ImplicitUsings>
    <EnableDynamicLoading>true</EnableDynamicLoading>
    <OutputPath>bin</OutputPath>
    <AppendTargetFrameworkToOutputPath>false</AppendTargetFrameworkToOutputPath>
  </PropertyGroup>

  <ItemGroup>
    <Reference Include="PolygonPounder.Scripting">
      <HintPath>$(PPEngineAssembly)</HintPath>
      <Private>false</Private>
    </Reference>
  </ItemGroup>

  <Target Name="PPCheckEngineAssembly" BeforeTargets="ResolveAssemblyReferences">
    <Error Condition="'$(PPEngineAssembly)' == ''"
           Text="Build the scripts from the editor, or pass -p:PPEngineAssembly=&lt;the editor's folder&gt;/Managed/PolygonPounder.Scripting.dll." />
  </Target>

</Project>
)";

constexpr std::string_view SpinScriptText = R"(using System;
using System.Numerics;
using PolygonPounder;

namespace {Name};

/// <summary>Turns its entity around the world's up axis.</summary>
public sealed class Spin : Script
{
	/// <summary>Turning speed; public fields can be set per entity in the editor's inspector.</summary>
	public float DegreesPerSecond = 45.0f;

	protected override void OnUpdate(float deltaTime)
	{
		float radians = DegreesPerSecond * deltaTime * (MathF.PI / 180.0f);
		Transform.Rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitY, radians) * Transform.Rotation;
	}
}
)";

constexpr std::string_view GameCMakeText =
	R"(# The game's C++ code: every .cpp file under Source. The editor compiles it (Compile, Ctrl+B) into Binaries/, from where
# the editor and the exported game load it.
cmake_minimum_required(VERSION 3.25)
project({Name} LANGUAGES CXX)

# The build of the engine to compile for: the PolygonPounder.cmake next to the editor, which passes it here.
if (NOT PP_ENGINE)
	message(FATAL_ERROR "Compile the game in the editor, or pass -DPP_ENGINE=<the editor's folder>/PolygonPounder.cmake")
endif()
include("${PP_ENGINE}")
PP_AddGameModule({Name} SOURCE_DIR Source)
)";

constexpr std::string_view GameModeHeaderText = R"(#pragma once

#include "Gameplay/GameModeBase.h"

#include "{Name}GameModeBase.generated.h"

/**
 * The game's rules: what the player plays as, and how. Project.json's GameMode names it, so the game makes one when it
 * starts, and the player's pawn starts at the scene's Player Start.
 */
UCLASS()
class A{Name}GameModeBase : public AGameModeBase
{
	GENERATED_BODY()

public:
	A{Name}GameModeBase();
};
)";

constexpr std::string_view GameModeSourceText = R"(#include "{Name}GameModeBase.h"

#include "Gameplay/DefaultPawn.h"

A{Name}GameModeBase::A{Name}GameModeBase()
{
	// The player flies (W, A, S, D, E and Q) and looks around with the mouse. To play as a pawn of your own, make its
	// class (Tools > New C++ Class..., with Pawn or Character as the parent) and name it here.
	DefaultPawnClass = ADefaultPawn::StaticClass();
}
)";

constexpr std::string_view SpinnerHeaderText = R"(#pragma once

#include "Gameplay/Actor.h"

#include "Spinner.generated.h"

/** Turns around the world's up axis. */
UCLASS()
class ASpinner : public AActor
{
	GENERATED_BODY()

public:
	void Tick(float DeltaSeconds) override;

	/** How fast it turns. Select an entity of this class in the editor to change it. */
	UPROPERTY(EditAnywhere)
	float DegreesPerSecond = 45.0f;
};
)";

constexpr std::string_view SpinnerSourceText = R"(#include "Spinner.h"

void ASpinner::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	AddActorWorldRotation(FRotator(0.0f, DegreesPerSecond * DeltaSeconds, 0.0f));
}
)";

constexpr std::string_view CppGitIgnoreText = R"(# What the C++ code is built into, with Intermediate.
Binaries/
)";

constexpr std::string_view CSharpGitIgnoreText = R"(# What the C# scripts are built into.
Scripts/bin/
Scripts/obj/
)";

constexpr std::string_view CommonGitIgnoreText =
	R"(# The editor's window layout, what it compiles, what games save when they play in it, and exported games.
Editor.ini
Intermediate/
Saved/
Export/
)";

bool WriteTextFile(const std::filesystem::path& File, std::string_view Text)
{
	std::error_code Error;
	std::filesystem::create_directories(File.parent_path(), Error);
	std::ofstream Stream(File, std::ios::binary);
	Stream << Text;
	if (!Text.empty() && Text.back() != '\n')
	{
		Stream << '\n';
	}
	Stream.close();
	return !Stream.fail();
}

/**
 * The start scene: something to look at, lit, and the template's code turning it. C++ games look at it from where the
 * game mode puts the player, C# games through a camera.
 */
FJson MakeStartScene(std::string_view Name, EProjectLanguage Language)
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	// Built-in meshes are saved by name ("builtin:Cube"); the manager only translates ids, it loads nothing.
	FAssetManager Assets{std::filesystem::path()};
	Assets.Register(EAssetType::Mesh, "builtin:Cube", CubeMeshId);

	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const glm::vec3 Up(0.0f, 1.0f, 0.0f);

	if (Language == EProjectLanguage::Cpp)
	{
		// Upright, as the player's pawn starts, facing the cube.
		const FEntity Start = Scene.CreateEntity("Player Start");
		FTransformComponent& StartTransform = Registry.GetComponent<FTransformComponent>(Start);
		StartTransform.Position = glm::vec3(3.0f, 1.5f, 5.0f);
		StartTransform.Rotation = glm::quatLookAt(glm::normalize(glm::vec3(-3.0f, 0.0f, -5.0f)), Up);
		Registry.AddComponent<FActorClassComponent>(Start).Classes.push_back(FScriptEntry{"PlayerStart", {}});
	}
	else
	{
		const FEntity Camera = Scene.CreateEntity("Camera");
		FTransformComponent& CameraTransform = Registry.GetComponent<FTransformComponent>(Camera);
		CameraTransform.Position = glm::vec3(3.0f, 2.5f, 5.0f);
		CameraTransform.Rotation =
			glm::quatLookAt(glm::normalize(glm::vec3(0.0f, 0.5f, 0.0f) - CameraTransform.Position), Up);
		Registry.AddComponent<FCameraComponent>(Camera);
	}

	const FEntity Sun = Scene.CreateEntity("Sun");
	Registry.GetComponent<FTransformComponent>(Sun).Rotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f)), Up);
	Registry.AddComponent<FDirectionalLightComponent>(Sun);

	// Solid, with its top at the height zero. A collider's default shape is the cube's.
	const FEntity Ground = Scene.CreateEntity("Ground");
	FTransformComponent& GroundTransform = Registry.GetComponent<FTransformComponent>(Ground);
	GroundTransform.Position = glm::vec3(0.0f, -0.5f, 0.0f);
	GroundTransform.Scale = glm::vec3(20.0f, 1.0f, 20.0f);
	FMeshRendererComponent& GroundMesh = Registry.AddComponent<FMeshRendererComponent>(Ground);
	GroundMesh.MeshId = CubeMeshId;
	GroundMesh.BaseColor = glm::vec4(0.45f, 0.47f, 0.5f, 1.0f);
	Registry.AddComponent<FColliderComponent>(Ground);

	const FEntity Cube = Scene.CreateEntity("Cube");
	Registry.GetComponent<FTransformComponent>(Cube).Position = glm::vec3(0.0f, 0.5f, 0.0f);
	FMeshRendererComponent& CubeMesh = Registry.AddComponent<FMeshRendererComponent>(Cube);
	CubeMesh.MeshId = CubeMeshId;
	CubeMesh.BaseColor = glm::vec4(0.9f, 0.45f, 0.2f, 1.0f);
	if (Language == EProjectLanguage::Cpp)
	{
		Registry.AddComponent<FActorClassComponent>(Cube).Classes.push_back(FScriptEntry{"Spinner", {}});
	}
	else
	{
		Registry.AddComponent<FScriptComponent>(Cube).Scripts.push_back(FScriptEntry{std::string(Name) + ".Spin", {}});
	}

	return FSceneSerializer(Types, &Assets).SaveScene(Scene);
}
} // namespace

std::string CheckProjectName(std::string_view Name)
{
	if (Name.empty())
	{
		return "A project needs a name";
	}
	if (Name.size() > MaxProjectNameLength)
	{
		return "A project name has at most " + std::to_string(MaxProjectNameLength) + " characters";
	}
	if (!IsUpper(Name.front()) || std::find_if_not(Name.begin(), Name.end(), IsIdentifierCharacter) != Name.end())
	{
		return "\"" + std::string(Name) +
			   "\" is not a PascalCase name (an upper case letter, then letters, digits or underscores); the game's "
			   "code is named after it";
	}
	if (Name == "System" || Name == "PolygonPounder" || Name == "Gameplay")
	{
		return "\"" + std::string(Name) + "\" is a name that the engine or .NET already use";
	}
	return {};
}

FProjectTemplateResult
CreateProjectFromTemplate(const std::filesystem::path& Root, std::string_view Name, EProjectLanguage Language)
{
	FProjectTemplateResult Result;
	Result.Error = CheckProjectName(Name);
	if (!Result.Error.empty())
	{
		return Result;
	}
	std::error_code Error;
	if (std::filesystem::exists(Root, Error))
	{
		if (!std::filesystem::is_directory(Root, Error))
		{
			Result.Error = "Cannot create a project in a file";
			return Result;
		}
		if (!std::filesystem::is_empty(Root, Error) || Error)
		{
			Result.Error = "The project's folder must be new or empty";
			return Result;
		}
	}

	FProject& Project = Result.Project;
	Project.Name = std::string(Name);
	Project.StartScene = StartScene;
	// The code's files as project relative paths and their contents, then everything else.
	std::vector<std::pair<std::string, std::string>> Files;
	std::string GitIgnore;
	if (Language == EProjectLanguage::Cpp)
	{
		Project.GameModule = Project.Name;
		Project.GameMode = Project.Name + "GameModeBase";
		// Unreal's usual names, for a pawn's SetupPlayerInputComponent. Up is positive for LookUp, as for the mouse,
		// where Unreal's pitch input looks down. The rates are a gamepad's: degrees per second.
		Project.Input.Actions = {{"Jump", "Space"}, {"Jump", "Gamepad_FaceButton_Bottom"}};
		Project.Input.Axes = {{"MoveForward", "W", 1.0f},
							  {"MoveForward", "S", -1.0f},
							  {"MoveForward", "Gamepad_LeftY", 1.0f},
							  {"MoveRight", "D", 1.0f},
							  {"MoveRight", "A", -1.0f},
							  {"MoveRight", "Gamepad_LeftX", 1.0f},
							  {"Turn", "MouseX", 0.2f},
							  {"LookUp", "MouseY", -0.2f},
							  {"TurnRate", "Gamepad_RightX", 150.0f},
							  {"LookUpRate", "Gamepad_RightY", -100.0f}};
		Files.emplace_back(GameCMakeFile, Expand(GameCMakeText, Name));
		const std::string GameMode = std::string(GameSourceFolder) + "/" + Project.GameMode;
		Files.emplace_back(GameMode + ".h", Expand(GameModeHeaderText, Name));
		Files.emplace_back(GameMode + ".cpp", Expand(GameModeSourceText, Name));
		Files.emplace_back(std::string(GameSourceFolder) + "/Spinner.h", SpinnerHeaderText);
		Files.emplace_back(std::string(GameSourceFolder) + "/Spinner.cpp", SpinnerSourceText);
		GitIgnore = CppGitIgnoreText;
	}
	else
	{
		const std::string ScriptsName = Project.Name + ".Scripts";
		Project.ScriptProject = "Scripts/" + ScriptsName + ".csproj";
		Project.ScriptAssemblies = {"Scripts/bin/" + ScriptsName + ".dll"};
		Files.emplace_back(Project.ScriptProject, Expand(ScriptProjectText, Name));
		Files.emplace_back("Scripts/Spin.cs", Expand(SpinScriptText, Name));
		GitIgnore = CSharpGitIgnoreText;
	}
	// JSON files are printed the way SaveJsonFile prints them.
	Files.emplace_back(FProject::FileName, WriteJson(SaveProject(Project)));
	Files.emplace_back(StartScene, WriteJson(MakeStartScene(Name, Language)));
	Files.emplace_back(".gitignore", GitIgnore + std::string(CommonGitIgnoreText));
	for (const auto& [Path, Text] : Files)
	{
		if (!WriteTextFile(Root / PathFromUtf8(Path), Text))
		{
			Result.Error = "Cannot write " + Path;
			return Result;
		}
		Result.Files.push_back(Path);
	}
	Result.bSuccess = true;
	return Result;
}

std::string AddGameModuleToProject(const std::filesystem::path& Root, std::string& OutModule)
{
	const std::filesystem::path ProjectFile = Root / FProject::FileName;
	std::string JsonError;
	std::optional<FJson> Document = LoadJsonFile(ProjectFile, &JsonError);
	FProjectLoadResult Loaded = Document ? LoadProject(*Document) : FProjectLoadResult{};
	if (!Loaded.bSuccess)
	{
		return std::string("Cannot read ") + FProject::FileName + ": " + (Document ? Loaded.Error : JsonError);
	}
	if (!Loaded.Project.GameModule.empty())
	{
		return "The project has C++ code already: " + Loaded.Project.GameModule;
	}
	if (const std::string Problem = CheckProjectName(Loaded.Project.Name); !Problem.empty())
	{
		return std::string("The C++ code is named after the project, and the Name in ") + FProject::FileName +
			   " cannot be used: " + Problem;
	}
	const std::filesystem::path CMakeFile = Root / GameCMakeFile;
	std::error_code Error;
	if (!std::filesystem::exists(CMakeFile, Error) &&
		!WriteTextFile(CMakeFile, Expand(GameCMakeText, Loaded.Project.Name)))
	{
		return std::string("Cannot write ") + GameCMakeFile;
	}
	const std::filesystem::path GitIgnoreFile = Root / ".gitignore";
	if (std::filesystem::exists(GitIgnoreFile, Error))
	{
		std::ofstream(GitIgnoreFile, std::ios::binary | std::ios::app) << '\n' << CppGitIgnoreText << "Intermediate/\n";
	}
	// Last, so that a project without its other files does not claim to have C++ code.
	(*Document)["GameModule"] = Loaded.Project.Name;
	if (!SaveJsonFile(ProjectFile, *Document))
	{
		return std::string("Cannot write ") + FProject::FileName;
	}
	OutModule = Loaded.Project.Name;
	return {};
}
