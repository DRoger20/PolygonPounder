#include "AgentGame.h"

#include "Graphics/Renderer.h"

#include <doctest/doctest.h>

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
	CHECK(Game.Device->GetErrorCount() == 0);
}
