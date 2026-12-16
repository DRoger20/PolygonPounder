#pragma once

#include "../../Graphics/GraphicsTestUtils.h"

#include "Core/Json.h"
#include "Editor/AgentApi.h"
#include "EditorHost/EditorInstance.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

/**
 * A game made the way an AI agent makes one: the editor as the Editor app runs it, on a project in a folder that goes
 * with it, and the agent API over it. The folder is in the build's, not the system's one for temporary files, where
 * MSBuild does not notice changed headers.
 */
struct FAgentGame
{
	std::filesystem::path Root;
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FEditorInstance> Instance;
	std::unique_ptr<FAgentApi> Api;

	explicit FAgentGame(const char* FolderName) : Root(std::filesystem::path(PP_TEST_GAMES_DIR) / FolderName)
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
		std::filesystem::create_directories(Root.parent_path(), Error);
	}

	FAgentGame(const FAgentGame&) = delete;
	FAgentGame& operator=(const FAgentGame&) = delete;

	~FAgentGame()
	{
		CloseEditor();
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	/** Opens the editor on the project and its start scene; false if there is no Vulkan device to do it with. */
	bool OpenEditor()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
			return false;
		}
		FEditorInstanceDesc Desc;
		Desc.Editor.ProjectRoot = Root;
		Desc.Editor.PlayerExecutable = PP_PLAYER_EXECUTABLE;
		Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
		Desc.DotNet = PP_DOTNET_EXECUTABLE;
		Desc.bKeepBuildServers = false;
		std::string Error;
		REQUIRE_MESSAGE(LoadGameBuildSettings(PP_GAME_BUILD_FILE, Desc.Editor.GameBuild, Error), Error);
		Instance = std::make_unique<FEditorInstance>();
		REQUIRE(Instance->Create(*Device, std::move(Desc)));
		REQUIRE(Instance->Get().OpenScene(Instance->GetStartScene()));
		Api = std::make_unique<FAgentApi>(Instance->Get());
		return true;
	}

	void CloseEditor()
	{
		Api.reset();
		Instance.reset();
		Device.reset();
	}

	/** Runs a request that must succeed without warnings, and returns its result. */
	FJson Ok(const FJson& Request)
	{
		const FJson Response = Api->Execute(Request);
		INFO(WriteJson(Response));
		REQUIRE(Response["Ok"] == true);
		CHECK_FALSE(Response.contains("Warnings"));
		return Response["Result"];
	}

	FJson Ok(const char* Command, FJson Args = FJson::object())
	{
		return Ok(FJson{{"Command", Command}, {"Args", std::move(Args)}});
	}

	/** Presses a key for one frame, then lets it go for one more. */
	void Tap(const char* Key)
	{
		Ok("SetInput", FJson{{"Keys", FJson::array({Key})}});
		Ok("Step", FJson{{"Frames", 1}});
		Ok("SetInput", FJson{{"Keys", FJson::array()}});
		Ok("Step", FJson{{"Frames", 1}});
	}

	/** Taps a key Count times. */
	void Tap(const char* Key, int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Tap(Key);
		}
	}
};
