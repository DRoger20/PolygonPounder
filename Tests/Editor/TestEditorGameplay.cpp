#include "../LogCapture.h"
#include "Core/EngineTypes.h"
#include "Core/Scene.h"
#include "Core/System.h"
#include "Editor/EditorGameplay.h"
#include "Gameplay/GameModule.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

// The editor's side of a game's C++ code, with the two versions of the test module (Tests/GameModules).

namespace
{
std::filesystem::path GetModuleFile(const char* Name)
{
	return std::filesystem::path(PP_TEST_GAME_MODULE_DIR) / GetGameModulePath(Name).filename();
}

/** A project's Binaries folder, removed afterwards, and the module file in it. */
struct FModuleProject
{
	std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_editor_gameplay";
	std::filesystem::path File = Folder / GetGameModulePath("Game");

	FModuleProject()
	{
		std::filesystem::remove_all(Folder);
		std::filesystem::create_directories(File.parent_path());
	}
	~FModuleProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	}
	FModuleProject(const FModuleProject&) = delete;
	FModuleProject& operator=(const FModuleProject&) = delete;

	/** As a build ends: the file gets the version's code. */
	void Compile(const char* Version) const
	{
		std::filesystem::copy_file(GetModuleFile(Version), File, std::filesystem::copy_options::overwrite_existing);
	}
};

bool HasClass(FEditorGameplay& Gameplay, const char* Name)
{
	const std::vector<std::string>& Classes = Gameplay.GetScriptClasses();
	return std::find(Classes.begin(), Classes.end(), Name) != Classes.end();
}

/** The default of a class's field, as the inspector shows it. */
FDynamicValue GetDefault(FEditorGameplay& Gameplay, const char* Class, const char* Field)
{
	const std::vector<FScriptField>* Fields = Gameplay.DescribeScript(Class);
	REQUIRE(Fields != nullptr);
	const auto Found =
		std::find_if(Fields->begin(), Fields->end(), [Field](const FScriptField& Item) { return Item.Name == Field; });
	REQUIRE(Found != Fields->end());
	return Found->Value;
}

/** Polls the watcher as the editor does, often enough for a change to settle. */
bool HasChanged(FEditorGameplay& Gameplay)
{
	return Gameplay.HaveScriptsChanged() || Gameplay.HaveScriptsChanged();
}
} // namespace

TEST_CASE("Without C++ code of its own, a project has the engine's classes")
{
	FEditorGameplay Gameplay;
	CHECK_FALSE(Gameplay.HasModule());
	CHECK_FALSE(Gameplay.IsModuleLoaded());
	CHECK(HasClass(Gameplay, "Actor"));
	// Abstract classes are not offered.
	CHECK_FALSE(HasClass(Gameplay, "ActorComponent"));
	CHECK(Gameplay.DescribeScript("Actor") != nullptr);
	CHECK(Gameplay.DescribeScript("Nobody") == nullptr);
	CHECK(Gameplay.ReloadScripts(nullptr));
	CHECK_FALSE(Gameplay.HaveScriptsChanged());
	FScene Scene;
	CHECK(Gameplay.GetLiveScripts(Scene, Scene.CreateEntity("A")).empty());
}

TEST_CASE("The editor loads a project's module once it is compiled, and again whenever it is compiled anew")
{
	const FModuleProject Project;
	FEditorGameplay Gameplay;
	FScopedLogCapture Log;
	Gameplay.SetModule(Project.File);
	CHECK(Gameplay.HasModule());
	CHECK_FALSE(Gameplay.IsModuleLoaded());
	CHECK_FALSE(HasClass(Gameplay, "Counter"));
	CHECK_FALSE(HasChanged(Gameplay));

	// The first build: the change is noticed, and the code is loaded.
	Project.Compile("CounterV1");
	CHECK(HasChanged(Gameplay));
	CHECK_FALSE(HasChanged(Gameplay));
	REQUIRE(Gameplay.ReloadScripts(nullptr));
	CHECK(Gameplay.IsModuleLoaded());
	CHECK(HasClass(Gameplay, "Counter"));
	CHECK(HasClass(Gameplay, "OldComponent"));
	CHECK(GetDefault(Gameplay, "Counter", "Step") == FDynamicValue(int32(1)));

	// The second: descriptions are read anew.
	Project.Compile("CounterV2");
	REQUIRE(Gameplay.ReloadScripts(nullptr));
	CHECK(GetDefault(Gameplay, "Counter", "Step") == FDynamicValue(int32(10)));
	CHECK_FALSE(HasClass(Gameplay, "OldComponent"));
	// Loading the file took it as seen.
	CHECK_FALSE(HasChanged(Gameplay));

	// A file that goes away is no news: the code stays.
	std::filesystem::remove(Project.File);
	CHECK_FALSE(HasChanged(Gameplay));
	CHECK(Gameplay.IsModuleLoaded());
	CHECK(Log.Messages.empty());

	// A module there already is loaded at once.
	Project.Compile("CounterV1");
	FEditorGameplay Again;
	Again.SetModule(Project.File);
	CHECK(Again.IsModuleLoaded());
	CHECK(HasClass(Again, "OldComponent"));
}

TEST_CASE("C++ code compiled while the game plays is loaded when play stops")
{
	const FModuleProject Project;
	Project.Compile("CounterV1");
	FEditorGameplay Gameplay;
	Gameplay.SetModule(Project.File);
	REQUIRE(Gameplay.IsModuleLoaded());

	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FScene Scene;
	const FEntity Meter = Scene.CreateEntity("Meter");
	Scene.GetRegistry().AddComponent<FActorClassComponent>(Meter).Classes = {{"Counter", {}}};
	FEngineLoop Loop;
	FGameplaySessionDesc Desc;
	Desc.Types = &Types;
	Desc.Loop = &Loop;
	{
		FScopedLogCapture Log;
		const auto Session = std::make_unique<FGameplaySessionSystem>(Gameplay.GetHost(), Scene, Desc);
		Session->OnUpdate(Scene, 0.1);
		const std::vector<FScriptEntry> Live = Gameplay.GetLiveScripts(Scene, Meter);
		REQUIRE(Live.size() == 1);
		CHECK(Live[0].ClassName == "Counter");

		Project.Compile("CounterV2");
		CHECK(Gameplay.ReloadScripts(&Scene));
		// Still the first version, which goes on running.
		CHECK(GetDefault(Gameplay, "Counter", "Step") == FDynamicValue(int32(1)));
		Session->OnUpdate(Scene, 0.1);
		CHECK(Log.Count("Counter V1 begins at Meter") == 1);
	}
	Gameplay.OnPlayStopped();
	CHECK(GetDefault(Gameplay, "Counter", "Step") == FDynamicValue(int32(10)));
	CHECK(Gameplay.GetLiveScripts(Scene, Meter).empty());
	// Once only.
	Project.Compile("CounterV1");
	Gameplay.OnPlayStopped();
	CHECK(GetDefault(Gameplay, "Counter", "Step") == FDynamicValue(int32(10)));
}
