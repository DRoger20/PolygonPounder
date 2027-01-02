#pragma once

#include "../Graphics/GraphicsTestUtils.h"

#include "Core/Json.h"
#include "Editor/AgentApi.h"
#include "Editor/Editor.h"

#include "FakeNavigation.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

/** A headless editor on a temporary project folder, and the agent API over it. */
struct FAgentFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FEditor> Editor;
	std::unique_ptr<FAgentApi> Api;
	std::filesystem::path Project = std::filesystem::temp_directory_path() / "pp_agent_project";
	/** Set before Init to give the editor play systems. */
	FPlaySystemsFactory PlaySystems;
	/** Set before Init to give the editor a stand-in for navigation, which Navigation then is. */
	bool bFakeNavigation = false;
	FFakeNavigation* Navigation = nullptr;
	/** Set before Init to let the editor compile materials: PP_SHADER_COMPILER. */
	std::string ShaderCompiler;
	/** Set before Init to give the editor a stand-in Player app (a small file: exports copy it, nothing runs it). */
	bool bFakePlayer = false;
	std::filesystem::path PlayerFolder = std::filesystem::temp_directory_path() / "pp_agent_player";

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		std::filesystem::remove_all(Project);
		std::filesystem::create_directories(Project / "Prefabs");
		std::ofstream(Project / "Prefabs" / "Crate.prefab.json")
			<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
				{ "Id": 0, "Name": "Crate", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } },
				{ "Id": 1, "Name": "Lid", "Parent": 0, "Components": { "NoSuchThing": {} } } ] })";
		FEditorDesc Desc;
		Desc.ProjectRoot = Project;
		Desc.PlaySystems = PlaySystems;
		Desc.GameBuild.ShaderCompiler = ShaderCompiler;
		if (bFakeNavigation)
		{
			Desc.Navigation = [this](const FRenderer&)
			{
				auto Made = std::make_unique<FFakeNavigation>();
				Navigation = Made.get();
				return Made;
			};
		}
		if (bFakePlayer)
		{
			std::filesystem::create_directories(PlayerFolder);
			std::ofstream(PlayerFolder / "Player.exe") << "player";
			Desc.PlayerExecutable = PlayerFolder / "Player.exe";
		}
		Editor = FEditor::Create(*Device, nullptr, Desc);
		REQUIRE(Editor != nullptr);
		Api = std::make_unique<FAgentApi>(*Editor);
		return true;
	}

	~FAgentFixture()
	{
		Api.reset();
		Editor.reset();
		std::error_code Error;
		std::filesystem::remove_all(Project, Error);
		std::filesystem::remove_all(PlayerFolder, Error);
	}

	FAgentFixture() = default;
	FAgentFixture(const FAgentFixture&) = delete;
	FAgentFixture& operator=(const FAgentFixture&) = delete;

	/** Runs a command and returns its response. */
	FJson Run(const char* Command, FJson Args = FJson::object())
	{
		return Api->Execute(FJson{{"Command", Command}, {"Args", std::move(Args)}});
	}

	/** Runs a command that must succeed and returns its result. */
	FJson Ok(const char* Command, FJson Args = FJson::object())
	{
		const FJson Response = Run(Command, std::move(Args));
		INFO(WriteJson(Response));
		REQUIRE(Response["Ok"] == true);
		return Response["Result"];
	}

	/** Runs a command that must fail and returns its error. */
	std::string Error(const char* Command, FJson Args = FJson::object())
	{
		const FJson Response = Run(Command, std::move(Args));
		INFO(WriteJson(Response));
		REQUIRE(Response["Ok"] == false);
		return Response["Error"].get<std::string>();
	}

	FScene& Scene() { return Editor->GetSession().GetScene(); }
};

#define REQUIRE_AGENT_FIXTURE(Name)                                                                                    \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
