#pragma once

#include "Editor/EditorScripting.h"

#include <optional>
#include <string>

/**
 * Scripting for editor tests, without .NET: one known class, Game.Player, with a float Speed and a string Title;
 * reloads and polls are counted.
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

	bool ReloadScripts(FScene* PlayScene) override
	{
		++NumReloads;
		LastPlayScene = PlayScene;
		return true;
	}

	bool HaveScriptsChanged() override
	{
		++NumPolls;
		const bool bWasChanged = bChanged;
		bChanged = false;
		return bWasChanged;
	}

	std::vector<FScriptField> PlayerFields{{"Speed", FDynamicValue(2.0f)},
										   {"Title", FDynamicValue(std::string("Hero"))}};
	std::vector<std::string> Classes{"Game.Enemy", "Game.Player"};
	bool bChanged = false;
	int32 NumDescribes = 0;
	int32 NumReloads = 0;
	int32 NumPolls = 0;
	/** The scene the last reload was given (null when nothing played); unset before the first reload. */
	std::optional<FScene*> LastPlayScene;
};
