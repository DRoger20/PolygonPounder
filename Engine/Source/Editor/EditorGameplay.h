#pragma once

#include "Core/FileWatcher.h"
#include "Editor/EditorScripting.h"
#include "Gameplay/GameplayHost.h"

#include <filesystem>
#include <functional>
#include <utility>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * The game's C++ code and its Blueprints as the editor uses them: the module that play mode runs (its host), which can
 * be compiled and loaded again while the editor runs, and the classes that the inspector offers for Actor components.
 * Without a module there still are the engine's own classes.
 *
 * Unlike scripts, neither is ever replaced while it runs: what is compiled or saved while the game plays is loaded when
 * play stops.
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
	const FBlueprintLibrary& GetBlueprints() const { return Host.GetBlueprints(); }

	/**
	 * Reads the Blueprints of the project, which may derive from the module's classes, so after SetModule. The registry
	 * and the assets must live longer than this.
	 */
	void SetBlueprints(std::filesystem::path InProjectRoot, const FTypeRegistry& InTypes, FAssetManager& InAssets);
	/**
	 * Reads the Blueprints again if a file of one has changed or is gone, or when play stops if the game plays. True if
	 * there was something to read. With bSearch new files are found too, for which all folders are looked through.
	 */
	bool RefreshBlueprints(bool bPlaying, bool bSearch);
	/** The same whatever the files' times say, for whoever has just written one. */
	void ReloadBlueprints(bool bPlaying);

	/** Grows whenever classes come, go or change. Those there were before are gone then. */
	uint32 GetClassesVersion() const { return ClassesVersion; }

	/** Once play has stopped, and its systems are gone: loads what was compiled or saved meanwhile. */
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
	/** The project relative paths of Blueprints, and when each was written. */
	using FFileTimes = std::vector<std::pair<std::string, std::filesystem::file_time_type>>;

	bool LoadModule();
	void LoadBlueprints();
	/** Or remembers to do so when play stops. Times are those of the files now. */
	void LoadBlueprints(bool bPlaying, FFileTimes Times);
	FFileTimes ReadBlueprintTimes(const std::vector<std::string>& Files) const;
	/** Forgets what was known of the classes. */
	void OnClassesChanged();

	FGameplayHost Host{true};
	std::filesystem::path ModuleFile;
	FFileWatcher Watcher{{}};
	bool bReloadWhenStopped = false;
	std::filesystem::path ProjectRoot;
	/** Null until SetBlueprints. */
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	/** As they were when they were read. */
	FFileTimes BlueprintTimes;
	bool bReadBlueprintsWhenStopped = false;
	std::map<std::string, std::optional<std::vector<FScriptField>>, std::less<>> Descriptions;
	std::vector<std::string> ClassNames;
	uint32 ClassesVersion = 0;
};
