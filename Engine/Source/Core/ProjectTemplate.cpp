#include "Core/ProjectTemplate.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <fstream>
#include <system_error>
#include <utility>

namespace
{
constexpr size_t MaxProjectNameLength = 64;
constexpr const char* StartScene = "Scenes/Main.scene.json";
// Ids for the built-in meshes, only meaningful while the start scene is written.
constexpr uint32 PlaneMeshId = 1;
constexpr uint32 CubeMeshId = 2;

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
    The game's C# scripts. The editor builds this project (Build Scripts, Ctrl+B) and loads bin/{Name}.Scripts.dll.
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

constexpr std::string_view GitIgnoreText =
	R"(# The scripts' build output, the editor's window layout, and exported games.
Scripts/bin/
Scripts/obj/
Editor.ini
Export/
)";

/** The start scene: something to look at, lit, and one script running. */
FJson MakeStartScene(std::string_view Name)
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	// Built-in meshes are saved by name ("builtin:Cube"); the manager only translates ids, it loads nothing.
	FAssetManager Assets{std::filesystem::path()};
	Assets.Register(EAssetType::Mesh, "builtin:Plane", PlaneMeshId);
	Assets.Register(EAssetType::Mesh, "builtin:Cube", CubeMeshId);

	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const glm::vec3 Up(0.0f, 1.0f, 0.0f);

	const FEntity Camera = Scene.CreateEntity("Camera");
	FTransformComponent& CameraTransform = Registry.GetComponent<FTransformComponent>(Camera);
	CameraTransform.Position = glm::vec3(3.0f, 2.5f, 5.0f);
	CameraTransform.Rotation =
		glm::quatLookAt(glm::normalize(glm::vec3(0.0f, 0.5f, 0.0f) - CameraTransform.Position), Up);
	Registry.AddComponent<FCameraComponent>(Camera);

	const FEntity Sun = Scene.CreateEntity("Sun");
	Registry.GetComponent<FTransformComponent>(Sun).Rotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f)), Up);
	Registry.AddComponent<FDirectionalLightComponent>(Sun);

	const FEntity Ground = Scene.CreateEntity("Ground");
	Registry.GetComponent<FTransformComponent>(Ground).Scale = glm::vec3(20.0f, 1.0f, 20.0f);
	FMeshRendererComponent& GroundMesh = Registry.AddComponent<FMeshRendererComponent>(Ground);
	GroundMesh.MeshId = PlaneMeshId;
	GroundMesh.BaseColor = glm::vec4(0.45f, 0.47f, 0.5f, 1.0f);

	const FEntity Cube = Scene.CreateEntity("Cube");
	Registry.GetComponent<FTransformComponent>(Cube).Position = glm::vec3(0.0f, 0.5f, 0.0f);
	FMeshRendererComponent& CubeMesh = Registry.AddComponent<FMeshRendererComponent>(Cube);
	CubeMesh.MeshId = CubeMeshId;
	CubeMesh.BaseColor = glm::vec4(0.9f, 0.45f, 0.2f, 1.0f);
	Registry.AddComponent<FScriptComponent>(Cube).Scripts.push_back(FScriptEntry{std::string(Name) + ".Spin", {}});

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
			   "\" is not a PascalCase name (an upper case letter, then letters, digits or underscores); it becomes "
			   "the namespace of the game's C# scripts";
	}
	if (Name == "System" || Name == "PolygonPounder")
	{
		return "\"" + std::string(Name) + "\" is a namespace scripts already use";
	}
	return {};
}

FProjectTemplateResult CreateProjectFromTemplate(const std::filesystem::path& Root, std::string_view Name)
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

	const std::string ScriptsName = std::string(Name) + ".Scripts";
	Result.Project.Name = std::string(Name);
	Result.Project.StartScene = StartScene;
	Result.Project.ScriptProject = "Scripts/" + ScriptsName + ".csproj";
	Result.Project.ScriptAssemblies = {"Scripts/bin/" + ScriptsName + ".dll"};

	// Every file as a project relative path and its contents, JSON files printed the way SaveJsonFile prints them.
	const std::pair<std::string, std::string> Files[] = {
		{FProject::FileName, WriteJson(SaveProject(Result.Project))},
		{StartScene, WriteJson(MakeStartScene(Name))},
		{Result.Project.ScriptProject, Expand(ScriptProjectText, Name)},
		{"Scripts/Spin.cs", Expand(SpinScriptText, Name)},
		{".gitignore", std::string(GitIgnoreText)},
	};
	for (const auto& [Path, Text] : Files)
	{
		const std::filesystem::path File = Root / std::filesystem::path(std::u8string(Path.begin(), Path.end()));
		std::filesystem::create_directories(File.parent_path(), Error);
		std::ofstream Stream(File, std::ios::binary);
		Stream << Text;
		if (!Text.empty() && Text.back() != '\n')
		{
			Stream << '\n';
		}
		Stream.close();
		if (!Stream)
		{
			Result.Error = "Cannot write " + Path;
			return Result;
		}
		Result.Files.push_back(Path);
	}
	Result.bSuccess = true;
	return Result;
}
