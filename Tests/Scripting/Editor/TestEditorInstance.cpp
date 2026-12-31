#include "AgentGame.h"

#include "Graphics/Renderer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <fstream>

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
