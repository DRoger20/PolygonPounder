#pragma once

#include "Editor/EditorScripting.h"

#include <optional>
#include <string>

/**
 * Scripting for editor tests, without .NET: one known class, Game.Player, with a float Speed and a string Title;
 * reloads and polls are counted. While a scene plays, every entity whose saved entries include Game.Player runs one,
 * whose live Speed is its saved one plus the frames played (LiveFrames).
 */
class FFakeEditorScripting final : public IEditorScripting
{
public:
	const std::vector<FScriptField>* DescribeScript(std::string_view ClassName) override
	{
		++NumDescribes;
		return ClassName == "Game.Player" ? &PlayerFields : nullptr;
	}

	const std::vector<std::string>& GetScriptClasses() override { return Classes; }

	std::vector<std::string> GetGameModes() override { return GameModes; }

	bool ReloadScripts(FScene* PlayScene) override
	{
		++NumReloads;
		LastPlayScene = PlayScene;
		return true;
	}

	void OnPlayStarting() override { ++NumPlayStarts; }

	bool HaveScriptsChanged() override
	{
		++NumPolls;
		const bool bWasChanged = bChanged;
		bChanged = false;
		return bWasChanged;
	}

	std::vector<FScriptEntry> GetLiveScripts(FScene& Scene, FEntity Entity) override
	{
		std::vector<FScriptEntry> Live;
		const FScriptComponent* Script = Scene.GetRegistry().FindComponent<FScriptComponent>(Entity);
		for (const FScriptEntry& Entry : Script != nullptr ? Script->Scripts : std::vector<FScriptEntry>{})
		{
			if (Entry.ClassName == "Game.Player")
			{
				FScriptEntry Running{Entry.ClassName, PlayerFields};
				Running.Fields[0].Value = FDynamicValue(2.0f + static_cast<float>(LiveFrames));
				Live.push_back(std::move(Running));
			}
		}
		return Live;
	}

	std::vector<FScriptField> PlayerFields{{"Speed", FDynamicValue(2.0f)},
										   {"Title", FDynamicValue(std::string("Hero"))}};
	std::vector<std::string> Classes{"Game.Enemy", "Game.Player"};
	std::vector<std::string> GameModes;
	bool bChanged = false;
	int32 NumDescribes = 0;
	int32 NumReloads = 0;
	int32 NumPolls = 0;
	int32 NumPlayStarts = 0;
	uint32 LiveFrames = 0;
	/** The scene the last reload was given (null when nothing played); unset before the first reload. */
	std::optional<FScene*> LastPlayScene;
};
