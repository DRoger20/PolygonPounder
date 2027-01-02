#include "AgentGame.h"

#include "Core/ImageIO.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Graphics/Renderer.h"
#include "Platform/Process.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

// What the editor app takes from a project's settings, besides its code (TestCppGame.cpp, TestFallingBlocks.cpp).

TEST_CASE("The editor draws as the project's rendering settings say, and reads them again at each play")
{
	FAgentGame Game("RenderingSettings");
	std::filesystem::create_directories(Game.Root);
	const auto WriteProject = [&](const std::string& Rendering)
	{
		std::ofstream(Game.Root / "Project.json")
			<< R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.scene.json", "Rendering": )"
			<< Rendering << " }";
	};
	std::ofstream(Game.Root / "Main.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
				{ "Id": 0, "Name": "Cube", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
	WriteProject(R"({ "AntiAliasing": 1, "ShadowMapSize": 512 })");
	if (!Game.OpenEditor())
	{
		return;
	}
	const FRenderer& Renderer = Game.Instance->Get().GetRenderer();
	CHECK(Renderer.GetAntiAliasing() == 1);
	CHECK(Renderer.GetShadowMapSize() == 512);

	WriteProject(R"({ "ShadowMapSize": 1024 })");
	Game.Ok("Play");
	CHECK(Renderer.GetAntiAliasing() == 4);
	CHECK(Renderer.GetShadowMapSize() == 1024);
	Game.Ok("Stop");

	// At once from the Project Settings window, whoever changes them.
	FEditor& Editor = Game.Instance->Get();
	const nvrhi::TextureHandle Target =
		Game.Device->CreateRenderTarget(640, 360, nvrhi::Format::RGBA8_UNORM, "RenderingSettings");
	REQUIRE(Target);
	Editor.GetProjectSettings().Open();
	const auto Frame = [&]
	{
		Editor.Frame(1.0, Target);
		Game.Device->EndOffscreenFrame();
	};
	Frame();
	// 1 again: not every device has 2 (lavapipe has 1 and 4).
	WriteProject(R"({ "AntiAliasing": 1, "ShadowMapSize": 256 })");
	std::filesystem::last_write_time(Game.Root / "Project.json",
									 std::filesystem::last_write_time(Game.Root / "Project.json") +
										 std::chrono::seconds(5));
	Frame();
	Frame();
	CHECK(Renderer.GetAntiAliasing() == 1);
	CHECK(Renderer.GetShadowMapSize() == 256);
	Frame();
	CHECK(Game.Device->GetErrorCount() == 0);
}

#if defined(PP_TEST_WITH_NAVIGATION)
TEST_CASE("The editor finds ways through a scene made in it, around what is solid, whether it plays or not")
{
	FAgentGame Game("Navigation");
	std::filesystem::create_directories(Game.Root);
	std::ofstream(Game.Root / "Project.json")
		<< R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.scene.json" })";
	std::ofstream(Game.Root / "Main.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })";
	if (!Game.OpenEditor())
	{
		return;
	}
	const auto AddBox = [&Game](const char* Name, const FJson& Position, const FJson& Scale)
	{
		Game.Ok("CreateEntity",
				FJson{{"Name", Name},
					  {"Components",
					   {{"Transform", {{"Position", Position}, {"Scale", Scale}}},
						{"MeshRenderer", {{"Mesh", "builtin:Cube"}}},
						// The shape of the mesh, which the editor's renderer has.
						{"Collider", {{"Shape", "Mesh"}}}}}});
	};
	AddBox("Ground", {0, -0.5, 0}, {16, 1, 16});
	AddBox("Wall", {0, 1, 0}, {1, 2, 10});
	Game.Ok("CreateEntity", FJson{{"Name", "Bounds"}, {"Components", {{"NavMeshBounds", {{"Size", {16, 8, 16}}}}}}});

	const FJson Across{{"From", {-4, 0, 0}}, {"To", {4, 0, 0}}};
	FJson Path = Game.Ok("FindPath", Across);
	CHECK(Path["Partial"] == false);
	CHECK(Path["Points"].size() >= 4);
	// Past the end of the wall, which is 5 m to the side, and 0.35 m of the character.
	CHECK(Path["Length"].get<float>() > 2.0f * std::sqrt(3.5f * 3.5f + 5.35f * 5.35f));
	CHECK(Path["Length"].get<float>() < 15.0f);

	// The game that plays has its scene, and the editor follows it.
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 2}});
	Game.Ok("DestroyEntity", FJson{{"Entity", "Wall"}});
	Path = Game.Ok("FindPath", Across);
	CHECK(Path["Length"].get<float>() == doctest::Approx(8.0f).epsilon(0.02));
	Game.Ok("Stop");
	Path = Game.Ok("FindPath", Across);
	CHECK(Path["Length"].get<float>() > 12.0f);
	CHECK(Game.Device->GetErrorCount() == 0);
}
#endif

#if defined(PP_TEST_WITH_PHYSICS)
TEST_CASE("The editor shows particles that lie on the edited scene, which stays as it is")
{
	FAgentGame Game("ParticleCollisions");
	std::filesystem::create_directories(Game.Root);
	std::ofstream(Game.Root / "Project.json")
		<< R"({ "Format": "PolygonPounderProject", "Version": 1, "StartScene": "Main.scene.json" })";
	std::ofstream(Game.Root / "Main.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })";
	if (!Game.OpenEditor())
	{
		return;
	}
	const auto AddBox = [&Game](const char* Name, const FJson& Position, FJson Components)
	{
		Components.update(FJson{{"Transform", {{"Position", Position}}},
								{"MeshRenderer", {{"Mesh", "builtin:Cube"}}},
								// The shape of the mesh, which the editor's renderer has.
								{"Collider", {{"Shape", "Mesh"}}}});
		Game.Ok("CreateEntity", FJson{{"Name", Name}, {"Components", Components}});
	};
	AddBox("Ground", {0, -0.5, 0}, FJson::object());
	AddBox("Crate", {0, 0.5, 0}, FJson{{"RigidBody", FJson::object()}});
	Game.Ok("CreateEntity",
			FJson{{"Name", "Debris"},
				  {"Components",
				   {{"Transform", {{"Position", {0, 3, 0}}}},
					{"ParticleSystem",
					 {{"Loop", false},
					  {"SpawnRate", 0},
					  {"BurstCount", 5},
					  {"ShapeRadius", 0},
					  {"Speed", {0, 0}},
					  {"Size", {0.2, 0.2}},
					  {"Lifetime", {60, 60}},
					  {"Acceleration", {0, -10, 0}},
					  {"Mesh", "builtin:Cube"},
					  {"Collision", "Bounce"}}}}}});
	FEditorSession& Session = Game.Instance->Get().GetSession();
	const FJson Before = Game.Ok("GetScene");
	const auto GetHeight = [&]
	{
		Game.Ok("Screenshot", FJson{{"Path", "Debris.png"}, {"Width", 64}, {"Height", 64}, {"ParticleSeconds", 6}});
		const FEntity Debris = Session.GetScene().FindEntityByName("Debris");
		const FParticleSystemComponent& System =
			Session.GetScene().GetRegistry().GetComponent<FParticleSystemComponent>(Debris);
		REQUIRE(System.Particles.size() == 5);
		return System.Particles[0].Position.y;
	};
	CHECK(GetHeight() == doctest::Approx(1.1f).epsilon(0.01));
	// The crate neither falls nor stays where it was when it is gone.
	CHECK(Game.Ok("GetScene") == Before);
	Game.Ok("DestroyEntity", FJson{{"Entity", "Crate"}});
	CHECK(GetHeight() == doctest::Approx(0.1f).epsilon(0.05));
	CHECK(Game.Device->GetErrorCount() == 0);
}
#endif

TEST_CASE("A material that an agent makes is on a game's meshes, in the editor and exported")
{
	FAgentGame Game("Materials");
	std::filesystem::create_directories(Game.Root);
	std::ofstream(Game.Root / "Project.json")
		<< R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Halves", "StartScene": "Main.scene.json" })";
	std::ofstream(Game.Root / "Main.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Id": 0, "Name": "Camera", "Components": {
				"Transform": { "Position": [0, 0, 2] }, "Camera": {} } } ] })";
	if (!Game.OpenEditor())
	{
		return;
	}
	// Green on the left and blue on the right, as the coordinates of textures grow.
	Game.Ok("SaveMaterial", *ParseJson(R"({ "Path": "Materials/Halves.material", "Material": { "Shading": "Unlit",
				"Material": { "Inputs": { "EmissiveColor": "3" } },
				"Nodes": [ { "Id": 1, "Type": "TextureCoordinate" },
						   { "Id": 2, "Type": "Step", "Inputs": { "Edge": 0.5, "Value": "1.U" } },
						   { "Id": 3, "Type": "Lerp", "Inputs": { "A": [0, 1, 0], "B": [0, 0, 1], "Alpha": "2" } } ] } })"));
	Game.Ok("CreateEntity", *ParseJson(R"({ "Name": "Box", "Components": { "MeshRenderer": {
				"Mesh": "builtin:Cube", "Material": "Materials/Halves.material" } } })"));
	Game.Ok("SaveScene");
	const auto CheckImage = [](const std::filesystem::path& File)
	{
		const std::optional<FImageData> Image = LoadImageFromFile(PathToUtf8(File));
		REQUIRE(Image);
		const FPixel Left = GetPixel(Image->Pixels, Image->Width, Image->Width / 2 - 6, Image->Height / 2);
		const FPixel Right = GetPixel(Image->Pixels, Image->Width, Image->Width / 2 + 6, Image->Height / 2);
		CHECK(Left.G > 150);
		CHECK(Left.B < 60);
		CHECK(Right.B > 150);
		CHECK(Right.G < 60);
	};
	Game.Ok("Screenshot",
			*ParseJson(R"({ "Path": "Saved/Editor.png", "Width": 64, "Height": 64, "Camera": "Scene" })"));
	CheckImage(Game.Root / "Saved" / "Editor.png");

	// The exported game has no compiler, but what was compiled.
	// Without Ok, which allows no warnings: a debug build of the engine says that it is one.
	const FJson Response =
		Game.Api->Execute(*ParseJson(R"({ "Command": "ExportGame", "Args": { "Path": "Export" } })"));
	REQUIRE_MESSAGE(Response["Ok"] == true, WriteJson(Response));
	const FJson& Exported = Response["Result"];
	CHECK(std::filesystem::is_regular_file(GetCompiledMaterialPath(Game.Root / "Export", "Materials/Halves.material")));
	FProcessDesc Desc;
	Desc.Program = Exported["Executable"].get<std::string>();
	const std::filesystem::path Screenshot = Game.Root / "Saved" / "Game.png";
	Desc.Arguments = {"--screenshot", PathToUtf8(Screenshot), "--size", "64x64", "--frames", "3"};
	std::string Error;
	const std::unique_ptr<FProcess> Process = FProcess::Start(Desc, &Error);
	REQUIRE_MESSAGE(Process != nullptr, Error);
	const int32 ExitCode = Process->Wait();
	const std::string Output = Process->ReadOutput();
	CHECK_MESSAGE(ExitCode == 0, Output);
	CHECK_MESSAGE(Output.find("Warning") == std::string::npos, Output);
	CheckImage(Screenshot);
	CHECK(Game.Device->GetErrorCount() == 0);
}

TEST_CASE("A game made of Blueprints plays in the editor, and exported without anything to compile")
{
	FAgentGame Game("Blueprints");
	std::filesystem::create_directories(Game.Root);
	std::ofstream(Game.Root / "Project.json")
		<< R"({ "Format": "PolygonPounderProject", "Version": 1, "Name": "Elevator", "StartScene": "Main.scene.json",
			"GameMode": "Rules", "Input": { "Actions": [ { "Name": "Up", "Key": "E" } ] } })";
	std::ofstream(Game.Root / "Main.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Id": 0, "Name": "Camera", "Components": {
				"Transform": { "Position": [0, 0, 8] }, "Camera": {} } } ] })";
	if (!Game.OpenEditor())
	{
		return;
	}
	Game.Ok("SaveBlueprint", *ParseJson(R"({ "Path": "Blueprints/Rules.blueprint", "Blueprint": {
				"Parent": "GameModeBase", "Variables": [ { "Name": "Floor", "Type": "Int" } ],
				"Nodes": [
					{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
					{ "Id": 2, "Type": "Delay", "Values": { "Seconds": 0.25 }, "Then": "3" },
					{ "Id": 3, "Type": "Print", "Values": { "Text": "The doors close" } },
					{ "Id": 4, "Type": "CustomEvent", "Name": "Arrive",
						"Parameters": [ { "Name": "Floors", "Type": "Int" } ], "Then": "5" },
					{ "Id": 5, "Type": "SetVariable", "Variable": "Floor", "Inputs": { "Value": "4.Floors" } } ] } })"));
	// Each press takes it up by a floor, and the third is the last.
	Game.Ok("SaveBlueprint", *ParseJson(R"({ "Path": "Blueprints/Lift.blueprint", "Blueprint": {
				"Variables": [ { "Name": "Height", "Type": "Float", "Default": 1, "Editable": true },
					{ "Name": "Presses", "Type": "Int" } ],
				"Nodes": [
					{ "Id": 1, "Type": "InputAction", "Action": "Up", "Then": { "Pressed": "2" } },
					{ "Id": 2, "Type": "Call", "Class": "Actor", "Function": "AddActorWorldOffset",
						"Inputs": { "Offset": "3" }, "Then": "5" },
					{ "Id": 3, "Type": "MakeVector", "Inputs": { "Y": "4" } },
					{ "Id": 4, "Type": "GetVariable", "Variable": "Height" },
					{ "Id": 5, "Type": "SetVariable", "Variable": "Presses", "Inputs": { "Value": "6" }, "Then": "8" },
					{ "Id": 6, "Type": "Add", "Inputs": { "A": "7" }, "Values": { "B": 1 } },
					{ "Id": 7, "Type": "GetVariable", "Variable": "Presses" },
					{ "Id": 8, "Type": "Cast", "Class": "Rules", "Inputs": { "Actor": "9" }, "Then": { "Then": "10" } },
					{ "Id": 9, "Type": "GetGameMode" },
					{ "Id": 10, "Type": "Call", "Class": "Rules", "Function": "Arrive",
						"Inputs": { "Target": "8.As", "Floors": "7" }, "Then": "11" },
					{ "Id": 11, "Type": "Branch", "Inputs": { "Condition": "12" }, "Then": { "True": "13" } },
					{ "Id": 12, "Type": "GreaterEqual", "Inputs": { "A": "7" }, "Values": { "B": 3 } },
					{ "Id": 13, "Type": "QuitGame" } ] } })"));
	Game.Ok("CreateEntity", *ParseJson(R"({ "Name": "Lift", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" },
				"Actor": { "Classes": [ { "Class": "Lift", "Fields": {
					"Height": { "Type": "Float", "Value": 2 } } } ] } } })"));
	Game.Ok("SaveScene");

	const auto GetLift = [&Game] { return Game.Ok("GetEntity", FJson{{"Entity", "Lift"}}); };
	Game.Ok("Play");
	Game.Ok("Step", FJson{{"Frames", 2}});
	Game.Tap("E", 2);
	const FJson Running = GetLift();
	CHECK(Running["Components"]["Transform"]["Position"][1] == 4.0f);
	CHECK(Running["RunningClasses"][0]["Fields"]["Presses"]["Value"] == 2);
	Game.Ok("SetInput", FJson{{"Keys", FJson::array({"E"})}});
	// Without Ok, as the answer has a warning that play stopped.
	const FJson Last = Game.Api->Execute(*ParseJson(R"({ "Command": "Step", "Args": { "Frames": 1 } })"));
	CHECK(Last["Result"]["Quit"] == true);
	CHECK(GetLift()["Components"]["Transform"]["Position"][1] == 0.0f);

	const FJson Response =
		Game.Api->Execute(*ParseJson(R"({ "Command": "ExportGame", "Args": { "Path": "Export" } })"));
	REQUIRE_MESSAGE(Response["Ok"] == true, WriteJson(Response));
	std::filesystem::create_directories(Game.Root / "Saved");
	FProcessDesc Desc;
	Desc.Program = Response["Result"]["Executable"].get<std::string>();
	Desc.Arguments = {
		"--screenshot", PathToUtf8(Game.Root / "Saved" / "Game.png"), "--size", "64x64", "--frames", "60"};
	std::string Error;
	const std::unique_ptr<FProcess> Process = FProcess::Start(Desc, &Error);
	REQUIRE_MESSAGE(Process != nullptr, Error);
	const int32 ExitCode = Process->Wait();
	const std::string Output = Process->ReadOutput();
	CHECK_MESSAGE(ExitCode == 0, Output);
	CHECK_MESSAGE(Output.find("Warning") == std::string::npos, Output);
	CHECK_MESSAGE(Output.find("The doors close") != std::string::npos, Output);
}
