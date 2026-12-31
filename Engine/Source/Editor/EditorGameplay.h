#pragma once

#include "Core/FileWatcher.h"
#include "Editor/EditorScripting.h"
#include "Gameplay/GameplayHost.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * The game's C++ code as the editor uses it: the module that play mode runs (its host), which can be compiled and
 * loaded again while the editor runs, and the classes that the inspector offers for Actor components. Without a module
 * there still are the engine's own classes.
 *
 * Unlike scripts, C++ code is never replaced while it runs: a module compiled while the game plays is loaded when play
 * stops.
 */
class FEditorGameplay final : public IEditorScripting
{
public:
	FEditorGameplay();

	/**
	 * Names the project's module, the file its code is compiled into, and loads it if it is there. Nothing else tells
	 * whether the project has C++ code. Not while the game plays.
	 */
	void SetModule(std::filesystem::path File);
	bool HasModule() const { return !ModuleFile.empty(); }
	/** False without a module, and while it cannot be used: not compiled yet, or for another build of the engine. */
	bool IsModuleLoaded() const { return Host.IsModuleLoaded(); }

	/** For play mode to run (FGameplaySessionSystem). */
	FGameplayHost& GetHost() { return Host; }
	const FClassRegistry& GetClasses() const { return Host.GetClasses(); }

	/** Once play has stopped, and its systems are gone: loads the module that was compiled meanwhile, if one was. */
	void OnPlayStopped();

	// IEditorScripting, for the classes of Actor components:

	const std::vector<FScriptField>* DescribeScript(std::string_view ClassName) override;
	/** Those an entity can have: no abstract ones. */
	const std::vector<std::string>& GetScriptClasses() override;
	std::vector<std::string> GetGameModes() override;
	/** Loads the module again, or when play stops if the game plays. True without a module. */
	bool ReloadScripts(FScene* PlayScene) override;
	bool HaveScriptsChanged() override;
	std::vector<FScriptEntry> GetLiveScripts(FScene& Scene, FEntity Entity) override;

private:
	bool LoadModule();

	FGameplayHost Host{true};
	std::filesystem::path ModuleFile;
	FFileWatcher Watcher{{}};
	bool bReloadWhenStopped = false;
	std::map<std::string, std::optional<std::vector<FScriptField>>, std::less<>> Descriptions;
	std::vector<std::string> ClassNames;
};
