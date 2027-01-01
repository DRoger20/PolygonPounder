#include "../../Graphics/GraphicsTestUtils.h"
#include "../../AnimatedFbx.h"
#include "../BuiltSample.h"

#include "Core/Components.h"
#include "Core/GameExport.h"
#include "Core/ImageIO.h"
#include "Core/Json.h"
#include "Core/LandscapeLibrary.h"
#include "Core/LandscapeTools.h"
#include "Core/PathUtf8.h"
#include "Graphics/Renderer.h"
#include "Platform/Input.h"
#include "Platform/Process.h"
#include "Runtime/Game.h"
#include "Scripting/ScriptHost.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

// Games as exported games run them: FGame in this process, and the Player executable as a child process.

namespace
{
constexpr double FrameSeconds = 1.0 / 60.0;

bool Contains(const std::string& Text, const std::string& Part)
{
	return Text.find(Part) != std::string::npos;
}

/** The number of the Board's cells (FallingBlocks) that are drawn, in one row. */
int32 CountDrawnCells(FScene& Scene, int32 Row)
{
	int32 Count = 0;
	for (int32 X = 0; X < 10; ++X)
	{
		const FEntity Cell = Scene.FindEntityByName("Cell " + std::to_string(X) + "," + std::to_string(Row));
		REQUIRE(Cell != NullEntity);
		Count += Scene.GetRegistry().FindComponent<FMeshRendererComponent>(Cell) != nullptr ? 1 : 0;
	}
	return Count;
}

/** A temporary folder for a project written by the test, removed afterwards. */
struct FTempProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_game_project";

	FTempProject()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
	}

	~FTempProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	FTempProject(const FTempProject&) = delete;
	FTempProject& operator=(const FTempProject&) = delete;

	void Write(const std::string& File, const std::string& Text) const
	{
		std::filesystem::create_directories((Root / File).parent_path());
		std::ofstream(Root / File) << Text;
	}
};

/** An environment variable that this process, and the programs it starts, have while this exists. */
class FScopedEnvironmentVariable
{
public:
	FScopedEnvironmentVariable(const char* InName, const std::string& Value) : Name(InName), OldValue(Get(InName))
	{
		Set(Value);
	}

	~FScopedEnvironmentVariable() { Set(OldValue); }

	FScopedEnvironmentVariable(const FScopedEnvironmentVariable&) = delete;
	FScopedEnvironmentVariable& operator=(const FScopedEnvironmentVariable&) = delete;

private:
	static std::string Get(const char* Name)
	{
#if defined(_WIN32)
		char* Value = nullptr;
		size_t Size = 0;
		std::string Text;
		if (_dupenv_s(&Value, &Size, Name) == 0 && Value != nullptr)
		{
			Text = Value;
		}
		std::free(Value);
		return Text;
#else
		const char* Value = std::getenv(Name);
		return Value != nullptr ? Value : std::string();
#endif
	}

	/** An empty value is the same as none. */
	void Set(const std::string& Value) const
	{
#if defined(_WIN32)
		_putenv_s(Name.c_str(), Value.c_str());
#else
		if (Value.empty())
		{
			unsetenv(Name.c_str());
		}
		else
		{
			setenv(Name.c_str(), Value.c_str(), 1);
		}
#endif
	}

	std::string Name;
	std::string OldValue;
};

/** Creating a game that must fail, returning the errors it logged. */
std::string CreateFailing(FRenderDevice& Device, const std::filesystem::path& Root)
{
	FGameDesc Desc;
	Desc.ProjectRoot = Root;
	FScopedLogCapture Capture;
	CHECK(FGame::Create(Device, Desc) == nullptr);
	return Capture.GetErrors();
}
} // namespace

TEST_CASE("A game plays its start scene with its scripts, reading the input it is given")
{
	REQUIRE_TEST_DEVICE(Device);
	const FBuiltSample Sample("FallingBlocks");

	FInputState Input;
	FGameDesc Desc;
	Desc.ProjectRoot = Sample.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE(Game != nullptr);
	CHECK(Game->GetProject().Name == "FallingBlocks");
	CHECK(Game->HasScripting());

	FScene& Scene = Game->GetScene();
	const FEntity Board = Scene.FindEntityByName("Board");
	REQUIRE(Board != NullEntity);
	CHECK(Scene.GetChildren(Board).empty());
	// The board script starts in the first frame: it makes the cells and shows the first piece at the top.
	Game->Update(FrameSeconds);
	CHECK(Scene.GetChildren(Board).size() == 200);
	CHECK(CountDrawnCells(Scene, 0) == 0);
	CHECK(CountDrawnCells(Scene, 18) + CountDrawnCells(Scene, 19) > 0);

	// Space drops the piece to the bottom.
	Input.BeginFrame();
	Input.SetKey(EKey::Space, true);
	Game->Update(FrameSeconds);
	Input.BeginFrame();
	Input.SetKey(EKey::Space, false);
	Game->Update(FrameSeconds);
	CHECK(CountDrawnCells(Scene, 0) > 0);

	// Escape quits: the game asks whoever runs it to close it.
	CHECK_FALSE(Game->IsQuitRequested());
	Input.BeginFrame();
	Input.SetKey(EKey::Escape, true);
	Game->Update(FrameSeconds);
	CHECK(Game->IsQuitRequested());

	// Drawn through the scene's camera: the well and the pieces are not the clear colour everywhere.
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(160, 120, nvrhi::Format::RGBA8_UNORM, "Game");
	REQUIRE(Game->Render(Target));
	Device->EndOffscreenFrame();
	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));
	const FPixel Corner = GetPixel(Pixels, 160, 0, 0);
	const FPixel Middle = GetPixel(Pixels, 160, 80, 60);
	CHECK_FALSE(PixelNear(Middle, Corner.R, Corner.G, Corner.B));
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("A game without a usable project or start scene is not created, and says why")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	CHECK(Contains(CreateFailing(*Device, Project.Root), "Cannot read"));

	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Empty" })");
	CHECK(Contains(CreateFailing(*Device, Project.Root), "names no start scene"));

	Project.Write("Project.json",
				  R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Scenes/Missing.scene.json" })");
	CHECK(Contains(CreateFailing(*Device, Project.Root), "Cannot load the scene Scenes/Missing.scene.json"));

	// A project without scripts needs no script host.
	Project.Write("Scenes/Main.scene.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Id": 0, "Name": "Cube",
					   "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })");
	Project.Write("Project.json",
				  R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Scenes/Main.scene.json" })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE(Game != nullptr);
	CHECK_FALSE(Game->HasScripting());
	CHECK(Game->GetScene().FindEntityByName("Cube") != NullEntity);
	Game->Update(FrameSeconds);
	// Without a game mode there is no player controller to capture the mouse.
	CHECK_FALSE(Game->WantsMouseCapture());
}

TEST_CASE("A game is drawn as its project's rendering settings say")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	Project.Write("Main.scene.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
					   { "Id": 0, "Name": "Cube", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } },
					   { "Id": 1, "Name": "Sun", "Components": { "DirectionalLight": {} } },
					   { "Id": 2, "Name": "Camera", "Components": { "Transform": { "Position": [0, 0, 3] },
																	 "Camera": {} } } ] })");
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(64, 64, nvrhi::Format::RGBA8_UNORM, "Game");
	const auto Draw = [&](const std::string& Rendering)
	{
		Project.Write("Project.json",
					  R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.scene.json")" +
						  Rendering + " }");
		FGameDesc Desc;
		Desc.ProjectRoot = Project.Root;
		std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
		REQUIRE(Game != nullptr);
		Game->Update(FrameSeconds);
		REQUIRE(Game->Render(Target));
		Device->EndOffscreenFrame();
		return Game;
	};
	std::unique_ptr<FGame> Game = Draw("");
	CHECK(Game->GetRenderer().GetAntiAliasing() == 4);
	CHECK(Game->GetRenderer().GetShadowMapSize() == 2048);
	CHECK(Game->GetRenderer().GetStats().NumShadowCascades == 1);
	Game = Draw(R"(, "Rendering": { "AntiAliasing": 1, "ShadowMapSize": 0 })");
	CHECK(Game->GetRenderer().GetAntiAliasing() == 1);
	CHECK(Game->GetRenderer().GetStats().NumShadowCascades == 0);
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("A game whose player controller does not show the cursor wants the mouse captured")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	Project.Write("Main.scene.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Main.scene.json", "GameMode": "GameModeBase" })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	FScopedLogCapture Capture;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	CHECK_FALSE(Game->WantsMouseCapture());
	Game->Update(FrameSeconds);
	CHECK(Game->WantsMouseCapture());
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
}

TEST_CASE("A click on a button of a game's menu goes to its scripts, and is no shot for the rest of the game")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "Game.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Menu.json", "ScriptAssemblies": ["Game.dll"] })");
	// A menu without a camera: its button is 100 x 100 in the top left corner of a 1080 x 1080 screen.
	Project.Write("Menu.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Menu", "Components": {
			"Script": { "Scripts": [ { "Class": "TestScripts.ButtonLogger" } ] } } },
		{ "Id": 2, "Name": "Play", "Parent": 1, "Components": {
			"Widget": { "Size": [100, 100] }, "Image": { "Color": [1, 0, 0, 1] },
			"Button": { "HoveredColor": [0, 1, 0, 1] } } },
		{ "Id": 3, "Name": "Gun", "Components": { "Script": { "Scripts": [ { "Class": "TestScripts.Gun" } ] } } }
	] })");
	FInputState Input;
	Input.SetScreenSize(glm::dvec2(1080.0));
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	FScopedLogCapture Capture(ELogVerbosity::Log);
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	const auto Frame = [&](const glm::dvec2& Cursor, bool bDown)
	{
		Input.BeginFrame();
		Input.SetCursorPosition(Cursor);
		Input.SetMouseButton(EMouseButton::Left, bDown);
		Capture.Messages.clear();
		Game->Update(FrameSeconds);
		return Capture.Messages;
	};
	using FLines = std::vector<std::string>;
	const glm::dvec2 OnButton(50.0);
	const glm::dvec2 Beside(500.0);
	Frame(Beside, false);
	CHECK(Frame(Beside, true) == FLines{"Bang"});
	CHECK(Frame(Beside, false).empty());
	CHECK(Frame(OnButton, false) == FLines{"Menu: Hovered Play"});

	nvrhi::TextureHandle Target = Device->CreateRenderTarget(108, 108, nvrhi::Format::RGBA8_UNORM, "Menu");
	Game->Render(Target);
	Device->EndOffscreenFrame();
	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));
	CHECK(PixelNear(GetPixel(Pixels, 108, 5, 5), 0, 255, 0, 1));

	CHECK(Frame(OnButton, true) == FLines{"Menu: Pressed Play"});
	CHECK(Frame(OnButton, true).empty());
	CHECK(Frame(OnButton, false) == FLines{"Menu: Released Play", "Menu: Clicked Play"});
	// Pressed on the button and let go of beside it: no click, and still no shot.
	CHECK(Frame(OnButton, true) == FLines{"Menu: Pressed Play"});
	CHECK(Frame(Beside, true) == FLines{"Menu: Unhovered Play"});
	CHECK(Frame(Beside, false) == FLines{"Menu: Released Play"});
	CHECK(Frame(Beside, true) == FLines{"Bang"});
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("A game goes from scene to scene, keeps what its scripts share, and saves the player's progress")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "Game.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "One.json", "ScriptAssemblies": ["Game.dll"] })");
	const std::string Runner = R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Runner", "Components": {
			"Script": { "Scripts": [ { "Class": "TestScripts.LevelRunner" } ] } } })";
	Project.Write("One.json", Runner + "] }");
	Project.Write("Two.json", Runner + R"(, { "Id": 2, "Name": "Only in Two", "Components": {} } ] })");
	Project.Write("Broken.json", "{ nonsense");
	FInputState Input;
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	Desc.SaveFolder = Project.Root / "Saves";
	using FLines = std::vector<std::string>;
	const auto Run =
		[&](FGame& Game, FScopedLogCapture& Capture, std::optional<EKey> Key, double Seconds = FrameSeconds)
	{
		Input.BeginFrame();
		if (Key)
		{
			Input.SetKey(*Key, true);
		}
		Capture.Messages.clear();
		Game.Update(Seconds);
		if (Key)
		{
			Input.SetKey(*Key, false);
		}
		return Capture.Messages;
	};
	{
		FScopedLogCapture Capture(ELogVerbosity::Log);
		const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
		REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
		CHECK(Game->GetScenePath() == "One.json");
		CHECK(Run(*Game, Capture, {}) == FLines{"One.json starts as level 1, kept entity gone"});
		CHECK(Run(*Game, Capture, EKey::L) == FLines{"Nothing saved"});

		// The next scene plays from the next frame on.
		CHECK(Run(*Game, Capture, EKey::N) == FLines{"Next: True"});
		CHECK(Game->GetScenePath() == "One.json");
		CHECK(Run(*Game, Capture, {}, 5.0) ==
			  FLines{"Cannot open the scene 'Two.json': the scene is being changed already",
					 "One.json ends, too late to load: False",
					 "Two.json starts as level 2, kept entity gone"});
		CHECK(Game->GetScenePath() == "Two.json");
		CHECK(Game->GetScene().FindEntityByName("Only in Two") != NullEntity);
		CHECK(Run(*Game, Capture, EKey::S).empty());

		// This one again.
		Game->GetScene().DestroyEntity(Game->GetScene().FindEntityByName("Only in Two"));
		CHECK(Run(*Game, Capture, EKey::R).empty());
		CHECK(Run(*Game, Capture, {}).back() == "Two.json starts as level 3, kept entity gone");
		CHECK(Game->GetScene().FindEntityByName("Only in Two") != NullEntity);

		// A scene that is missing or broken leaves the one that plays, and says why.
		CHECK(Run(*Game, Capture, EKey::M) ==
			  FLines{"Cannot open the scene 'Missing.json': the project has no such file", "Missing: False"});
		CHECK(Run(*Game, Capture, EKey::B).empty());
		const FLines Broken = Run(*Game, Capture, {});
		REQUIRE(Broken.size() == 1);
		CHECK(Contains(Broken[0], "Cannot load the scene Broken.json: "));
		CHECK(Game->GetScenePath() == "Two.json");
		CHECK(Run(*Game, Capture, EKey::L) == FLines{"Saved: 2 in Two.json"});
	}
	CHECK(std::filesystem::exists(Desc.SaveFolder / "Slot 1.save.json"));
	// The next run of the game finds it.
	FScopedLogCapture Capture(ELogVerbosity::Log);
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	CHECK(Run(*Game, Capture, EKey::L) ==
		  FLines{"One.json starts as level 1, kept entity gone", "Saved: 2 in Two.json"});
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("A game shows its loading scene while it reads the next one, and streams the pieces of a large one")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "Game.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "World.json", "LoadingScene": "Loading.json", "ScriptAssemblies": ["Game.dll"] })");
	Project.Write("Loading.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Name": "Bar", "Components": { "Widget": {}, "Image": {}, "ProgressBar": { "ShowsLoading": true },
			"Script": { "Scripts": [ { "Class": "TestScripts.LoadingScreen" } ] } } } ] })");
	// The images take a while to read.
	std::string Walls;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const std::string File = "Wall" + std::to_string(Index) + ".png";
		FImageData Image;
		Image.Width = 1024;
		Image.Height = 1024;
		Image.Pixels.assign(static_cast<size_t>(Image.Width) * Image.Height * 4, static_cast<uint8>(60 * Index));
		REQUIRE(SavePng((Project.Root / File).string(), Image));
		Walls += R"({ "Name": "Wall", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube", "Texture": ")" + File +
				 R"(" } } }, )";
	}
	Project.Write("World.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ )" + Walls +
					  R"({ "Name": "Eye", "Components": { "Camera": {},
							"Script": { "Scripts": [ { "Class": "TestScripts.LevelRunner" } ] } } },
						{ "Name": "Near", "Components": { "LevelStreaming": { "Scene": "House.json", "LoadDistance": 20 } } },
						{ "Name": "Far", "Transform": { "Position": [500, 0, 0] },
							"Components": { "LevelStreaming": { "Scene": "House.json", "LoadDistance": 20 } } } ] })");
	Project.Write("House.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Name": "House", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube", "Texture": "Wall0.png" },
			"Script": { "Scripts": [ { "Class": "TestScripts.LevelRunner" } ] } } } ] })");
	Project.Write("Broken.json", "{ nonsense");

	FInputState Input;
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	Desc.SaveFolder = Project.Root / "Saves";
	FScopedLogCapture Capture(ELogVerbosity::Log);
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	CHECK(Game->GetScenePath() == "Loading.json");
	int32 NumLoadingFrames = 0;
	const auto Start = std::chrono::steady_clock::now();
	while (Game->GetScenePath() == "Loading.json" &&
		   std::chrono::steady_clock::now() - Start < std::chrono::seconds(60))
	{
		FScene& Scene = Game->GetScene();
		const float Percent =
			Scene.GetRegistry().GetComponent<FProgressBarComponent>(Scene.FindEntityByName("Bar")).Percent;
		Game->Update(FrameSeconds);
		CHECK(Percent >= 0.0f);
		CHECK(Percent <= 1.0f);
		++NumLoadingFrames;
	}
	REQUIRE(Game->GetScenePath() == "World.json");
	CHECK(NumLoadingFrames > 1);
	CHECK(Capture.Count("Loading") >= 1);
	CHECK(Capture.Count("Loaded: True") == 1);

	// The house that is near comes while the game plays, and its script with it; the other one does not.
	const auto CountHouses = [&Game]()
	{
		int32 Count = 0;
		Game->GetScene().GetRegistry().ForEach<FNameComponent>([&Count](FEntity, const FNameComponent& Name)
															   { Count += Name.Name == "House" ? 1 : 0; });
		return Count;
	};
	for (int32 Frame = 0; Frame < 2000 && CountHouses() == 0; ++Frame)
	{
		Game->Update(FrameSeconds);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	Game->Update(FrameSeconds);
	CHECK(CountHouses() == 1);
	CHECK(Capture.Count("World.json starts as level") == 2);

	// A broken scene is never shown a loading scene for, or the game goes on from that one.
	Input.BeginFrame();
	Input.SetKey(EKey::B, true);
	Game->Update(FrameSeconds);
	Input.SetKey(EKey::B, false);
	for (int32 Frame = 0; Frame < 2000 && Capture.Count("Cannot load the scene Broken.json: ") == 0; ++Frame)
	{
		Input.BeginFrame();
		Game->Update(FrameSeconds);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(Capture.Count("Cannot load the scene Broken.json: ") == 1);
	CHECK(Game->GetScenePath() == "World.json");
	CHECK_FALSE(Game->IsQuitRequested());
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("A game with a loading scene ends when its start scene cannot be played")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Broken.json", "LoadingScene": "Loading.json" })");
	Project.Write("Loading.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })");
	Project.Write("Broken.json", "{ nonsense");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.SaveFolder = Project.Root / "Saves";
	FScopedLogCapture Capture;
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	for (int32 Frame = 0; Frame < 2000 && !Game->IsQuitRequested(); ++Frame)
	{
		Game->Update(FrameSeconds);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(Game->IsQuitRequested());
	CHECK(Capture.Count("There is nothing to play after the loading scene, so the game ends") == 1);

	// A loading scene that is broken itself is done without.
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Loading.json", "LoadingScene": "Broken.json" })");
	const std::unique_ptr<FGame> Plain = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Plain != nullptr, Capture.GetErrors());
	CHECK(Plain->GetScenePath() == "Loading.json");
}

#if PP_TEST_WITH_PHYSICS
TEST_CASE("A game's pause menu stops what falls, and its button lets it fall on")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "Game.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Main.json", "ScriptAssemblies": ["Game.dll"] })");
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Menu", "Components": {
			"Widget": { "AnchorMax": [1, 1], "Size": [0, 0], "Visible": false },
			"Script": { "Scripts": [ { "Class": "TestScripts.PauseMenu" } ] } } },
		{ "Id": 2, "Name": "Resume", "Parent": 1, "Components": {
			"Widget": { "Size": [100, 100] }, "Image": {}, "Button": { "DefaultFocus": true } } },
		{ "Id": 3, "Name": "Ball", "Components": {
			"Transform": { "Position": [0, 50, 0] }, "RigidBody": {}, "Collider": { "Shape": "Sphere" } } }
	] })");
	FInputState Input;
	Input.SetScreenSize(glm::dvec2(1080.0));
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	FScopedLogCapture Capture;
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	FScene& Scene = Game->GetScene();
	const FEntity Ball = Scene.FindEntityByName("Ball");
	const FEntity Menu = Scene.FindEntityByName("Menu");
	const auto GetHeight = [&]() { return Scene.GetRegistry().GetComponent<FTransformComponent>(Ball).Position.y; };
	const auto IsMenuOpen = [&]() { return Scene.GetRegistry().GetComponent<FWidgetComponent>(Menu).bVisible; };
	const auto Run = [&](int32 NumFrames, bool bKey, bool bMouse, bool bGamepad)
	{
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Input.BeginFrame();
			Input.SetCursorPosition(glm::dvec2(50.0));
			Input.SetKey(EKey::P, bKey);
			Input.SetMouseButton(EMouseButton::Left, bMouse);
			Input.SetGamepadButton(EGamepadButton::FaceBottom, bGamepad);
			Game->Update(FrameSeconds);
		}
	};
	Run(30, false, false, false);
	CHECK(GetHeight() < 49.0f);

	// It is closed with the mouse on its button, with a gamepad, which begins there, and with the key again.
	for (const int32 Way : {0, 1, 2})
	{
		CAPTURE(Way);
		Run(1, true, false, false);
		CHECK(IsMenuOpen());
		const float Height = GetHeight();
		Run(30, false, false, false);
		CHECK(GetHeight() == Height);
		Run(1, Way == 2, Way == 0, Way == 1);
		Run(1, false, false, false);
		CHECK_FALSE(IsMenuOpen());
		Run(5, false, false, false);
		CHECK(GetHeight() < Height);
		// It goes on from where it was: it has not caught up on the time of the menu, half a second at 5 m/s or more.
		CHECK(GetHeight() > Height - 2.0f);
	}
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
}

TEST_CASE("A game's scripts play effects, and those of prefabs go when they are over")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "Game.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Main.json", "ScriptAssemblies": ["Game.dll"] })");
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Switch", "Components": {
			"Script": { "Scripts": [ { "Class": "TestScripts.EffectSwitch" } ] } } },
		{ "Id": 2, "Name": "Fountain", "Components": { "ParticleSystem": { "Playing": false, "SpawnRate": 60,
			"BurstCount": 10, "Lifetime": [0.5, 0.5], "Texture": "builtin:Smoke" } } },
		{ "Id": 3, "Name": "Camera", "Components": { "Transform": { "Position": [0, 1, 8] }, "Camera": {} } }
	] })");
	Project.Write("Explosion.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Explosion", "Components": { "ParticleSystem": { "Loop": false, "Duration": 0.1,
			"SpawnRate": 0, "BurstCount": 50, "Lifetime": [0.2, 0.4], "DestroyWhenFinished": true } } }
	] })");
	FInputState Input;
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Input = &Input;
	FScopedLogCapture Capture;
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	const FScene& Scene = Game->GetScene();
	const auto Play = [&](int32 NumFrames, std::optional<EKey> Pressed = std::nullopt)
	{
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Input.BeginFrame();
			if (Pressed)
			{
				Input.SetKey(*Pressed, Frame == 0);
			}
			Game->Update(FrameSeconds);
		}
	};
	const FParticleSystemComponent& Fountain =
		Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Scene.FindEntityByName("Fountain"));
	CHECK(Fountain.TextureId != InvalidTextureId);
	Play(10);
	CHECK(Fountain.NumParticles == 0);
	// Its particles are there in the frame in which the script plays it, and begin to end after half a second.
	Play(1, EKey::F);
	CHECK(Fountain.NumParticles >= 10);
	Play(20, EKey::F);
	CHECK(Fountain.NumParticles >= 25);
	Play(1, EKey::G);
	const int32 NumStopped = Fountain.NumParticles;
	Play(5, EKey::G);
	CHECK(Fountain.NumParticles == NumStopped);
	Play(40);
	CHECK(Fountain.NumParticles == 0);

	Play(1, EKey::E);
	const FEntity Explosion = Scene.FindEntityByName("Explosion");
	REQUIRE(Scene.GetRegistry().IsValid(Explosion));
	CHECK(Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Explosion).NumParticles == 50);
	// They come from where the script has put it, not from where the prefab was made.
	CHECK(Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Explosion).Particles.front().Position.y > 2.5f);
	const nvrhi::TextureHandle Target = Device->CreateRenderTarget(64, 64, nvrhi::Format::RGBA8_UNORM, "Game Target");
	CHECK(Game->Render(Target));
	Device->EndOffscreenFrame();
	CHECK(Game->GetRenderer().GetStats().NumParticles == 50);
	CHECK(Device->GetErrorCount() == 0);
	Play(30, EKey::E);
	CHECK_FALSE(Scene.GetRegistry().IsValid(Explosion));
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
}

TEST_CASE("A game plays the animations of its models, and what is in their hands goes along")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.json" })");
	Project.Write("Pole.fbx", MakePoleFbx());
	// A crate stands on the ground where the flag, which is solid, will come by.
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Pole", "Components": { "AnimationPlayer": {
			"Skeleton": "Pole.fbx", "Animation": "Pole.fbx#Slide", "Loop": false } } },
		{ "Id": 2, "Name": "Skin", "Parent": 1, "Components": { "MeshRenderer": { "Mesh": "Pole.fbx#Pole" } } },
		{ "Id": 3, "Name": "Hand", "Parent": 1, "Components": {
			"BoneAttachment": { "Bone": "Tip" }, "Transform": { "Position": [0, -0.5, 0] },
			"RigidBody": { "Type": "Kinematic" }, "Collider": { "HalfExtents": [0.2, 0.4, 0.2] } } },
		{ "Id": 4, "Name": "Ground", "Components": { "Transform": { "Position": [0, -0.5, 0] },
			"RigidBody": { "Type": "Static" }, "Collider": { "HalfExtents": [20, 0.5, 20] } } },
		{ "Id": 5, "Name": "Crate", "Components": { "Transform": { "Position": [1.5, 0.5, 0] },
			"RigidBody": {}, "Collider": {} } },
		{ "Id": 6, "Name": "Camera", "Components": { "Transform": { "Position": [0, 1, 8] }, "Camera": {} } }
	] })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	FScopedLogCapture Capture;
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	FScene& Scene = Game->GetScene();
	const FAnimationPlayerComponent& Player =
		Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Scene.FindEntityByName("Pole"));
	const auto PositionOf = [&](const char* Name)
	{ return glm::vec3(Scene.GetWorldMatrix(Scene.FindEntityByName(Name))[3]); };
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Game->Update(FrameSeconds);
	}
	CHECK(Player.Duration == doctest::Approx(1.0f));
	CHECK(Player.Position == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(PositionOf("Hand").x == doctest::Approx(1.0f).epsilon(0.02));
	CHECK(PositionOf("Hand").y == doctest::Approx(0.5f).epsilon(0.02));
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		Game->Update(FrameSeconds);
	}
	CHECK(Player.bFinished);
	CHECK(PositionOf("Hand").x == doctest::Approx(2.0f).epsilon(0.01));
	// Pushed along: they touch at 0.2 m and 0.5 m from their middles.
	CHECK(PositionOf("Crate").x > 2.6f);
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(64, 64, nvrhi::Format::RGBA8_UNORM, "Game");
	CHECK(Game->Render(Target));
	Device->EndOffscreenFrame();
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
	CHECK(Device->GetErrorCount() == 0);
}

#if defined(PP_TEST_WITH_NAVIGATION)
TEST_CASE("A game's scripts find their way over the nav mesh of its scene")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "TestScripts.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.json",
		"ScriptAssemblies": ["TestScripts.dll"] })");
	// The wall has a way around it at its near end only: the other one is at the edge of the ground.
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Ground", "Components": {
			"Transform": { "Position": [0, -0.5, 0], "Scale": [20, 1, 20] }, "Collider": {} } },
		{ "Id": 2, "Name": "Wall", "Components": {
			"Transform": { "Position": [0, 1, -3], "Scale": [1, 2, 14] }, "Collider": {} } },
		{ "Id": 3, "Name": "Bounds", "Components": { "NavMeshBounds": { "Size": [20, 6, 20] } } },
		{ "Id": 4, "Name": "Flag", "Components": { "Transform": { "Position": [4, 0, 0] } } },
		{ "Id": 5, "Name": "Walker", "Components": {
			"Transform": { "Position": [-4, 0.9, 0] },
			"Collider": { "Shape": "Capsule", "HalfExtents": [0.35, 0.55, 0.35] },
			"Character": {},
			"Script": { "Scripts": [ { "Class": "TestScripts.PathWalker",
				"Fields": { "Goal": { "Type": "Entity", "Value": 4 } } } ] } } }
	] })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	FScopedLogCapture Capture(ELogVerbosity::Log);
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	const auto GetPlace = [&Game]
	{
		FScene& Scene = Game->GetScene();
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Scene.FindEntityByName("Walker")).Position;
	};
	float NearestToCamera = 0.0f;
	for (int32 Frame = 0; Frame < 400 && Capture.Count("Walker is there") == 0; ++Frame)
	{
		Game->Update(FrameSeconds);
		NearestToCamera = std::max(NearestToCamera, GetPlace().z);
	}
	CHECK_MESSAGE(Capture.Count("partial: False") == 1, Capture.GetErrors());
	CHECK_MESSAGE(Capture.Count("Walker is there") == 1, Capture.GetErrors());
	CHECK(NearestToCamera > 4.0f);
	CHECK(GetPlace().x == doctest::Approx(4.0f).epsilon(0.1));
	CHECK(std::abs(GetPlace().z) < 0.3f);
	CHECK(Capture.GetErrors() == "no error was logged");
}

TEST_CASE("A game's characters walk over the hills of its landscape, along the nav mesh")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	std::filesystem::copy_file(PP_TEST_SCRIPTS_ASSEMBLY, Project.Root / "TestScripts.dll");
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.json",
		"ScriptAssemblies": ["TestScripts.dll"] })");
	// A ridge across the way, too long to go around it.
	FLandscapeBrush Ridge;
	Ridge.Radius = 7.0f;
	Ridge.Falloff = 1.0f;
	Ridge.Amount = 2.5f;
	const std::vector<glm::vec2> Way = {{0.0f, -60.0f}, {0.0f, 60.0f}};
	const std::shared_ptr<const FLandscape> Ground =
		ApplyLandscapeBrush(*FLandscape::MakeFlat({2, 2, 1.0f}), Ridge, Way);
	REQUIRE(SaveLandscapeToFile(*Ground, Project.Root / "Landscapes" / "Hills.landscape"));
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Ground", "Components": {
			"Landscape": { "Landscape": "Landscapes/Hills.landscape" }, "Collider": { "Shape": "Mesh" } } },
		{ "Id": 3, "Name": "Bounds", "Components": { "NavMeshBounds": { "Size": [30, 12, 20] } } },
		{ "Id": 4, "Name": "Flag", "Components": { "Transform": { "Position": [9, 0, 0] } } },
		{ "Id": 5, "Name": "Walker", "Components": {
			"Transform": { "Position": [-9, 0.9, 0] },
			"Collider": { "Shape": "Capsule", "HalfExtents": [0.35, 0.55, 0.35] },
			"Character": {},
			"Script": { "Scripts": [ { "Class": "TestScripts.PathWalker",
				"Fields": { "Goal": { "Type": "Entity", "Value": 4 } } } ] } } }
	] })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	FScopedLogCapture Capture(ELogVerbosity::Log);
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	float Highest = 0.0f;
	float Farthest = 0.0f;
	for (int32 Frame = 0; Frame < 900 && Capture.Count("Walker is there") == 0; ++Frame)
	{
		Game->Update(FrameSeconds);
		FScene& Scene = Game->GetScene();
		const glm::vec3 Place =
			Scene.GetRegistry().GetComponent<FTransformComponent>(Scene.FindEntityByName("Walker")).Position;
		const float Feet = Place.y - 0.9f;
		Highest = std::max(Highest, Feet);
		Farthest = std::max(Farthest, std::abs(Feet - *Ground->GetHeight(glm::vec2(Place.x, Place.z))));
	}
	CHECK_MESSAGE(Capture.Count("partial: False") == 1, Capture.GetErrors());
	CHECK_MESSAGE(Capture.Count("Walker is there") == 1, Capture.GetErrors());
	CHECK(Highest > 2.3f);
	// A capsule on a slope touches it with its side, so its middle is a little higher above it.
	CHECK(Farthest < 0.2f);
	CHECK(Capture.GetErrors() == "no error was logged");
}
#endif

TEST_CASE("A game's colliders take their shapes from the meshes the renderer loaded")
{
	REQUIRE_TEST_DEVICE(Device);
	FTempProject Project;
	Project.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.json" })");
	// A wedge that rises along X from the ground to 1 m, and one that the crate drawn with the cube falls on.
	Project.Write("Wedge.obj",
				  "v -1 0 -1\nv 1 0 -1\nv -1 0 1\nv 1 0 1\nv 1 1 -1\nv 1 1 1\n"
				  "f 1 3 6 5\nf 1 2 4 3\nf 2 5 6 4\nf 1 5 2\nf 3 4 6\n");
	Project.Write("Main.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Ground", "Components": {
			"MeshRenderer": { "Mesh": "builtin:Plane" }, "Transform": { "Scale": [20, 1, 20] },
			"RigidBody": { "Type": "Static" }, "Collider": { "Shape": "Mesh" } } },
		{ "Id": 2, "Name": "Wedge", "Components": {
			"Transform": { "Position": [5, 0, 0] },
			"RigidBody": { "Type": "Static" }, "Collider": { "Shape": "ConvexHull", "Mesh": "Wedge.obj" } } },
		{ "Id": 3, "Name": "Crate", "Components": {
			"Transform": { "Position": [0, 2, 0] }, "MeshRenderer": { "Mesh": "builtin:Cube" },
			"RigidBody": {}, "Collider": { "Shape": "ConvexHull" } } },
		{ "Id": 4, "Name": "Slider", "Components": {
			"Transform": { "Position": [5, 2, 0], "Scale": [0.5, 0.5, 0.5] }, "MeshRenderer": { "Mesh": "builtin:Cube" },
			"RigidBody": {}, "Collider": { "Shape": "ConvexHull", "Friction": 0 } } }
	] })");
	FGameDesc Desc;
	Desc.ProjectRoot = Project.Root;
	FScopedLogCapture Capture;
	const std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	REQUIRE_MESSAGE(Game != nullptr, Capture.GetErrors());
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Game->Update(FrameSeconds);
	}
	const auto PositionOf = [&](const char* Name)
	{
		FScene& Scene = Game->GetScene();
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Scene.FindEntityByName(Name)).Position;
	};
	CHECK(PositionOf("Crate").y == doctest::Approx(0.5f).epsilon(0.05));
	// Down the slope, toward the wedge's low end.
	CHECK(PositionOf("Slider").x < 4.0f);
	CHECK(PositionOf("Slider").y > 0.2f);
}
#endif

TEST_CASE("The player runs a project's game offscreen and saves what it shows, and so does the game exported")
{
	if (!HasTestDevice())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	const FBuiltSample Sample("FallingBlocks");
	const std::filesystem::path Screenshot = Sample.Root / "Player.png";

	const auto Run = [](const std::string& Program, std::vector<std::string> Arguments, std::string& OutOutput)
	{
		FProcessDesc Desc;
		Desc.Program = Program;
		Desc.Arguments = std::move(Arguments);
		std::string Error;
		const std::unique_ptr<FProcess> Process = FProcess::Start(Desc, &Error);
		REQUIRE_MESSAGE(Process != nullptr, Error);
		const int32 ExitCode = Process->Wait();
		OutOutput = Process->ReadOutput();
		return ExitCode;
	};
	const auto RunPlayer = [&Run](std::vector<std::string> Arguments, std::string& OutOutput)
	{ return Run(PP_PLAYER_EXECUTABLE, std::move(Arguments), OutOutput); };

	std::string Output;
	const std::u8string Root = Sample.Root.generic_u8string();
	const std::u8string ScreenshotPath = Screenshot.generic_u8string();
	CHECK_MESSAGE(RunPlayer({"--project",
							 std::string(Root.begin(), Root.end()),
							 "--screenshot",
							 std::string(ScreenshotPath.begin(), ScreenshotPath.end()),
							 "--size",
							 "160x120",
							 "--frames",
							 "30"},
							Output) == 0,
				  Output);
	const std::optional<FImageData> Image = LoadImageFromFile(Screenshot.string());
	REQUIRE(Image.has_value());
	CHECK(Image->Width == 160);
	CHECK(Image->Height == 120);
	CHECK_FALSE(Contains(Output, "Warning"));
	CHECK_FALSE(Contains(Output, "Error"));

	// Exported (here into the project, which the export leaves out of the content), the game runs from its own folder
	// without being told where its project is, and plays exactly the same.
	FGameExportDesc Export;
	Export.ProjectRoot = Sample.Root;
	Export.OutputFolder = Sample.Root / "Export";
	Export.PlayerExecutable = PP_PLAYER_EXECUTABLE;
	Export.DotNetRoot = FindDotNetRoot();
	const FGameExportResult Exported = ExportGame(Export);
	REQUIRE_MESSAGE(Exported.bSuccess, Exported.Error);
	CHECK(Exported.Warnings.empty());
	CHECK(Exported.Executable.stem() == "FallingBlocks");
	const auto HasFile = [&Exported](const std::string& File)
	{ return std::find(Exported.Files.begin(), Exported.Files.end(), File) != Exported.Files.end(); };
	CHECK(HasFile("Managed/PolygonPounder.Scripting.dll"));
	CHECK(HasFile("DotNet/LICENSE.txt"));
	CHECK(HasFile(Sample.Project.StartScene));
	REQUIRE(Sample.Project.ScriptAssemblies.size() == 1);
	CHECK(HasFile(Sample.Project.ScriptAssemblies[0]));
	for (const std::string& File : Exported.Files)
	{
		CHECK_FALSE_MESSAGE((File.ends_with(".cs") || File.ends_with(".csproj") || File.starts_with("Export/")), File);
	}
	const std::u8string ExportedScreenshot = (Sample.Root / "Exported.png").generic_u8string();
	const std::u8string ExportedGame = Exported.Executable.generic_u8string();
	const std::vector<std::string> ExportedArguments = {
		"--screenshot",
		std::string(ExportedScreenshot.begin(), ExportedScreenshot.end()),
		"--size",
		"160x120",
		"--frames",
		"30"};
	// It brings its own .NET: where the installed one is said to be, there is nothing.
	const std::filesystem::path NoDotNet = Sample.Root / "NoDotNet";
	std::filesystem::create_directories(NoDotNet);
	const FScopedEnvironmentVariable DotNetRoot("DOTNET_ROOT", PathToUtf8(NoDotNet));
	CHECK_MESSAGE(Run(std::string(ExportedGame.begin(), ExportedGame.end()), ExportedArguments, Output) == 0, Output);
	CHECK_FALSE_MESSAGE(Contains(Output, "Warning"), Output);
	CHECK_FALSE_MESSAGE(Contains(Output, "Error"), Output);
	const std::optional<FImageData> ExportedImage = LoadImageFromFile((Sample.Root / "Exported.png").string());
	REQUIRE(ExportedImage.has_value());
	CHECK(ExportedImage->Pixels == Image->Pixels);
	// Without that, its scripts could not have run there.
	std::filesystem::remove_all(Export.OutputFolder / "DotNet");
	Run(std::string(ExportedGame.begin(), ExportedGame.end()), ExportedArguments, Output);
	CHECK_MESSAGE(Contains(Output, "Cannot find the .NET runtime"), Output);

	// The licences of what is in the game are in it too.
	CHECK(HasFile("ThirdPartyLicenses.txt"));
	std::ifstream LicenseFile(Export.OutputFolder / "ThirdPartyLicenses.txt", std::ios::binary);
	const std::string Licenses((std::istreambuf_iterator<char>(LicenseFile)), std::istreambuf_iterator<char>());
	for (const char* Part : {"Marcus Geelnard", "Niels Lohmann", "Sean Barrett", "NVIDIA", "Apache License"})
	{
		CHECK_MESSAGE(Contains(Licenses, Part), Part);
	}

	// A folder without a game fails, saying why.
	const std::filesystem::path Empty = Sample.Root / "Empty";
	std::filesystem::create_directories(Empty);
	const std::u8string EmptyPath = Empty.generic_u8string();
	CHECK(RunPlayer({"--project", std::string(EmptyPath.begin(), EmptyPath.end()), "--screenshot", "Never.png"},
					Output) != 0);
	CHECK(Contains(Output, "Cannot read"));
	CHECK(RunPlayer({"--size", "wide"}, Output) != 0);
	CHECK(Contains(Output, "--size expects"));

	// Without --size the screenshot, like the window, has the size Project.json's Window asks for.
	FTempProject Sized;
	Sized.Write("Scenes/Main.scene.json",
				R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
					{ "Id": 0, "Name": "Camera", "Components": { "Camera": {} } },
					{ "Id": 1, "Name": "Cube", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })");
	Sized.Write("Project.json", R"({ "Format": "PolygonPounderProject", "Version": 1,
		"StartScene": "Scenes/Main.scene.json", "Window": { "Width": 96, "Height": 64, "Fullscreen": true } })");
	const std::u8string SizedRoot = Sized.Root.generic_u8string();
	const std::u8string SizedShot = (Sized.Root / "Sized.png").generic_u8string();
	const std::vector<std::string> SizedArguments = {std::string("--project"),
													 std::string(SizedRoot.begin(), SizedRoot.end()),
													 std::string("--screenshot"),
													 std::string(SizedShot.begin(), SizedShot.end())};
	CHECK_MESSAGE(RunPlayer(SizedArguments, Output) == 0, Output);
	std::optional<FImageData> SizedImage = LoadImageFromFile((Sized.Root / "Sized.png").string());
	REQUIRE(SizedImage.has_value());
	CHECK(SizedImage->Width == 96);
	CHECK(SizedImage->Height == 64);
	std::vector<std::string> Resized = SizedArguments;
	Resized.insert(Resized.end(), {"--size", "32x24", "--windowed"});
	CHECK_MESSAGE(RunPlayer(Resized, Output) == 0, Output);
	SizedImage = LoadImageFromFile((Sized.Root / "Sized.png").string());
	REQUIRE(SizedImage.has_value());
	CHECK(SizedImage->Width == 32);
	CHECK(SizedImage->Height == 24);
}
