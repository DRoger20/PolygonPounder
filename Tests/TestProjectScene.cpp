#include "Core/AssetManager.h"
#include "Core/EngineTypes.h"
#include "Core/ProjectScene.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/System.h"
#include "LogCapture.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>

namespace
{
/** A project with one scene, removed afterwards. */
struct FSceneProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_project_scene";
	FTypeRegistry Types;
	FAssetManager Assets{Root};

	FSceneProject()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root / "Scenes");
		RegisterEngineTypes(Types);
		FScene Scene;
		Scene.CreateEntity("Hero");
		REQUIRE(FSceneSerializer(Types).SaveSceneToFile(Scene, Root / "Scenes" / "One.scene.json"));
	}
	~FSceneProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FSceneProject(const FSceneProject&) = delete;
	FSceneProject& operator=(const FSceneProject&) = delete;
};
} // namespace

TEST_CASE("A game asks for a scene of its project by its path, and hears when there is none")
{
	const FSceneProject Project;
	FEngineLoop Loop;
	CHECK(RequestProjectScene(Loop, Project.Assets, "Scenes/One.scene.json", "Test"));
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>("Scenes/One.scene.json"));
	// Written in another way, it is the same scene.
	CHECK(RequestProjectScene(Loop, Project.Assets, "Scenes\\.\\One.scene.json", "Test"));
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>("Scenes/One.scene.json"));

	FScopedLogCapture Log;
	CHECK_FALSE(RequestProjectScene(Loop, Project.Assets, "Scenes/Two.scene.json", "Test"));
	CHECK(Log.Count("Cannot open the scene 'Scenes/Two.scene.json': the project has no such file") == 1);
	CHECK_FALSE(RequestProjectScene(Loop, Project.Assets, "Scenes", "Test"));
	CHECK(Log.Count("Cannot open the scene 'Scenes': the project has no such file") == 1);
	for (const char* Path : {"", "../One.scene.json", "C:/One.scene.json"})
	{
		CAPTURE(Path);
		CHECK_FALSE(RequestProjectScene(Loop, Project.Assets, Path, "Test"));
	}
	CHECK(Log.Count("it is not a path inside the project") == 3);
	CHECK_FALSE(Loop.TakeRequestedScene().has_value());
}

TEST_CASE("A game asks for its scene to start anew, also one without a path")
{
	FEngineLoop Loop;
	CHECK(RequestSceneRestart(Loop, "Test"));
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>(""));
	Loop.SetScenePath("Scenes/One.scene.json");
	CHECK(RequestSceneRestart(Loop, "Test"));
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>("Scenes/One.scene.json"));
}

TEST_CASE("While a scene ends for the next one, the game cannot ask for a third")
{
	class FAsksTooLate : public FSystem
	{
	public:
		FAsksTooLate(FEngineLoop& InLoop, const FAssetManager& InAssets) : Loop(InLoop), Assets(InAssets) {}
		~FAsksTooLate() override
		{
			RequestProjectScene(Loop, Assets, "Scenes/One.scene.json", "Test");
			RequestSceneRestart(Loop, "Test");
		}

	private:
		FEngineLoop& Loop;
		const FAssetManager& Assets;
	};

	const FSceneProject Project;
	FEngineLoop Loop;
	Loop.AddSystem(std::make_unique<FAsksTooLate>(Loop, Project.Assets));
	FScopedLogCapture Log;
	Loop.EndScene();
	CHECK(Log.Count("Cannot open the scene 'Scenes/One.scene.json': the scene is being changed already") == 1);
	CHECK(Log.Count("Cannot start the scene anew: it is being changed already") == 1);
	CHECK_FALSE(Loop.TakeRequestedScene().has_value());
}

TEST_CASE("A scene of the project loads, with what is wrong with it in the log")
{
	FSceneProject Project;
	FScene Scene;
	{
		FScopedLogCapture Log;
		REQUIRE(
			LoadProjectScene(Scene, {"Scenes/One.scene.json", std::nullopt}, Project.Types, Project.Assets, "Test"));
		CHECK(Log.Messages.empty());
	}
	CHECK_FALSE(Scene.FindEntityByName("Hero").IsNull());

	std::ofstream(Project.Root / "Scenes" / "Broken.scene.json") << "{ nonsense";
	std::ofstream(Project.Root / "Scenes" / "Odd.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Id": 0, "Name": "A", "Components": { "Unheard": {} } } ] })";
	FScopedLogCapture Log;
	FScene Broken;
	CHECK_FALSE(
		LoadProjectScene(Broken, {"Scenes/Broken.scene.json", std::nullopt}, Project.Types, Project.Assets, "Test"));
	CHECK(Log.Count("Cannot load the scene Scenes/Broken.scene.json: ") == 1);
	FScene Odd;
	CHECK(LoadProjectScene(Odd, {"Scenes/Odd.scene.json", std::nullopt}, Project.Types, Project.Assets, "Test"));
	CHECK(Log.Count("Scenes/Odd.scene.json: ") == 1);
	CHECK(Log.Count("Unheard") == 1);

	// A document that was read before takes the place of the file.
	FScene Read;
	FLevelChange Change{"Scenes/Broken.scene.json", LoadJsonFile(Project.Root / "Scenes" / "One.scene.json")};
	CHECK(LoadProjectScene(Read, Change, Project.Types, Project.Assets, "Test"));
	CHECK_FALSE(Read.FindEntityByName("Hero").IsNull());
}
