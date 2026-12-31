#include "../LogCapture.h"
#include "Core/Assert.h"
#include "Core/EngineTypes.h"
#include "Core/Scene.h"
#include "Core/System.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/GameModule.h"
#include "Gameplay/GameplayHost.h"
#include "Platform/DynamicLibrary.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

// Tests/GameModules has two versions of a module, and libraries that cannot be loaded as one.

namespace
{
std::filesystem::path GetModuleFile(const char* Name)
{
	return std::filesystem::path(PP_TEST_GAME_MODULE_DIR) / GetGameModulePath(Name).filename();
}

/** A folder for the test, removed afterwards. */
struct FModuleFolder
{
	std::filesystem::path Path = std::filesystem::temp_directory_path() / "PolygonPounderModuleTest";

	FModuleFolder()
	{
		std::filesystem::remove_all(Path);
		std::filesystem::create_directories(Path);
	}
	~FModuleFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}
	FModuleFolder(const FModuleFolder&) = delete;
	FModuleFolder& operator=(const FModuleFolder&) = delete;
};

struct FGameplayFixture
{
	FTypeRegistry Types;
	FScene Scene;
	FEngineLoop Loop;

	FGameplayFixture() { RegisterEngineTypes(Types); }

	FEntity AddEntity(const char* Name, const char* ClassName, std::vector<FScriptField> Fields = {})
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = {{ClassName, std::move(Fields)}};
		return Entity;
	}

	std::unique_ptr<FGameplaySessionSystem> Play(FGameplayHost& Host, const char* GameInstance = "")
	{
		FGameplaySessionDesc Desc;
		Desc.Types = &Types;
		Desc.Loop = &Loop;
		Desc.GameInstance = GameInstance;
		return std::make_unique<FGameplaySessionSystem>(Host, Scene, Desc);
	}
};

/** The value a running actor has for a property. */
std::optional<FDynamicValue> GetLive(const FGameplayHost& Host, FEntity Entity, std::string_view Property)
{
	for (const FScriptEntry& Entry : Host.GetWorld()->GetLiveClasses(Entity))
	{
		for (const FScriptField& Field : Entry.Fields)
		{
			if (Field.Name == Property)
			{
				return Field.Value;
			}
		}
	}
	return std::nullopt;
}

size_t CountFiles(const std::filesystem::path& Folder)
{
	std::error_code Error;
	size_t Count = 0;
	for (auto It = std::filesystem::directory_iterator(Folder, Error);
		 !Error && It != std::filesystem::directory_iterator();
		 It.increment(Error))
	{
		++Count;
	}
	return Count;
}
} // namespace

TEST_CASE("A game module's classes run in the program's scene")
{
	FGameplayFixture Fixture;
	FGameplayHost Host(false);
	REQUIRE(Host.LoadModule(GetModuleFile("CounterV1")));
	CHECK(Host.IsModuleLoaded());
	const UClass* Class = Host.GetClasses().Find("Counter");
	REQUIRE(Class != nullptr);
	CHECK(Class->GetDescription() == "Counts ticks, in the first version of the module.");
	CHECK(Class->IsChildOf(AActor::StaticClass()));
	// A module lists its own classes only, so the engine's are there once, as the program has them.
	CHECK(Host.GetClasses().Find("Actor") == AActor::StaticClass());

	const FEntity Entity = Fixture.AddEntity("Meter", "Counter", {{"Step", int32(3)}});
	{
		// The module's log is the program's.
		FScopedLogCapture Log;
		std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
		REQUIRE(Host.GetWorld() != nullptr);
		Session->OnFixedUpdate(Fixture.Scene, 1.0 / 60.0);
		Session->OnUpdate(Fixture.Scene, 0.1);
		Session->OnUpdate(Fixture.Scene, 0.1);
		CHECK(Log.Count("Counter V1 begins at Meter") == 1);
		CHECK(Log.Messages.size() == 1);
		CHECK(GetLive(Host, Entity, "Count") == FDynamicValue(int32(6)));
		CHECK(Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position.x == 2.0f);
	}
	CHECK(Host.GetWorld() == nullptr);
}

TEST_CASE("A module is unloaded once its host lets go of it, and loads afresh")
{
	const std::filesystem::path File = GetModuleFile("CounterV1");
	for (int Run = 0; Run < 2; ++Run)
	{
		CAPTURE(Run);
		{
			FGameplayFixture Fixture;
			FGameplayHost Host(false);
			REQUIRE(Host.LoadModule(File));
			CHECK(FDynamicLibrary::IsLoaded(File));
			const FEntity Entity = Fixture.AddEntity("Meter", "Counter");
			std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
			Session->OnUpdate(Fixture.Scene, 0.1);
			CHECK(GetLive(Host, Entity, "Count").has_value());
		}
		// Nothing of the module may stay behind: the program forgets its types when it goes (it exports only its entry
		// points, so that no other image holds on to it).
		CHECK_FALSE(FDynamicLibrary::IsLoaded(File));
	}
}

TEST_CASE("What a game keeps between levels is of its module, from the first level to the last")
{
	const std::filesystem::path File = GetModuleFile("CounterV1");
	FScopedLogCapture Log;
	{
		FGameplayFixture Fixture;
		FGameplayHost Host(false);
		REQUIRE(Host.LoadModule(File));
		Fixture.AddEntity("Meter", "Counter");
		FSystem* Session = nullptr;
		for (int32 Level = 0; Level < 3; ++Level)
		{
			Session = Fixture.Loop.AddSystem(Fixture.Play(Host, "CounterInstance"));
			Fixture.Loop.Tick(Fixture.Scene, 0.1);
			if (Level < 2)
			{
				Fixture.Loop.EndScene();
				// It is still there, though no world is.
				CHECK(Host.GetWorld() == nullptr);
				CHECK(Log.Count("The counter instance goes") == 0);
			}
		}
		CHECK(Log.Count("The counter instance starts") == 1);
		CHECK(Log.Count("Level 3") == 1);
		CHECK(Log.Count("The counter instance ends") == 0);
		CHECK(Fixture.Loop.RemoveSystem(Session));
		CHECK(Log.Count("The counter instance ends after 3 levels") == 1);
		CHECK(Log.Count("The counter instance goes") == 1);

		// The next game has one of its own.
		Fixture.Loop.AddSystem(Fixture.Play(Host, "CounterInstance"));
		Fixture.Loop.Tick(Fixture.Scene, 0.1);
		CHECK(Log.Count("The counter instance starts") == 2);
		CHECK(Log.Count("Level 1") == 2);

		// A module is not replaced under it, not even when no level follows the one that ended.
		Fixture.Loop.EndScene();
		CHECK(Log.Count("The counter instance goes") == 1);
		REQUIRE(Host.LoadModule(GetModuleFile("CounterV2")));
		CHECK(Log.Count("The counter instance goes") == 2);
	}
	CHECK_FALSE(FDynamicLibrary::IsLoaded(File));
}

TEST_CASE("A game instance that is none is said, and the game plays with a plain one")
{
	FGameplayFixture Fixture;
	FGameplayHost Host(false);
	REQUIRE(Host.LoadModule(GetModuleFile("CounterV1")));
	FScopedLogCapture Log;
	for (const char* Name : {"Missing", "Counter"})
	{
		CAPTURE(Name);
		const std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host, Name);
		REQUIRE(Host.GetWorld()->GetGameInstance() != nullptr);
		CHECK(Host.GetWorld()->GetGameInstance()->GetClass() == UGameInstance::StaticClass());
	}
	CHECK(Log.Count("The game instance Missing is no C++ class of the game: the game plays with a plain one") == 1);
	CHECK(Log.Count("The game instance Counter is no game instance (UGameInstance)") == 1);

	const std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
	CHECK(Host.GetWorld()->GetGameInstance() != nullptr);
	CHECK(Log.Messages.size() == 2);
}

TEST_CASE("A failed check in a module fails in the program")
{
	FGameplayFixture Fixture;
	FGameplayHost Host(false);
	REQUIRE(Host.LoadModule(GetModuleFile("CounterV1")));
	Fixture.AddEntity("Meter", "Counter", {{"Step", int32(1000)}});
	FScopedLogCapture Log;
	std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
	// The tests' handler throws the expression, through the module back into the program.
	std::string Thrown;
	try
	{
		Session->OnUpdate(Fixture.Scene, 0.1);
	}
	catch (const std::exception& Error)
	{
		Thrown = Error.what();
	}
	CHECK(Thrown == "Count < 0");
	INFO("Logged: ", Log.GetErrors());
	CHECK(Log.Count("The module's checks fail in the program") == 1);
}

TEST_CASE("A module is replaced by its next build, whose file can be written while the old one runs")
{
	const FModuleFolder Folder;
	const std::filesystem::path File = Folder.Path / GetGameModulePath("Game").filename();
	std::filesystem::copy_file(GetModuleFile("CounterV1"), File);

	FGameplayFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Meter", "Counter");
	FGameplayHost Host(true);
	REQUIRE(Host.LoadModule(File));
	CHECK(Host.GetClasses().Find("OldComponent") != nullptr);
	FScopedLogCapture Log;
	for (const char* Version : {"CounterV2", "CounterV1", "CounterV2"})
	{
		CAPTURE(Version);
		{
			std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
			Session->OnUpdate(Fixture.Scene, 0.1);
			// The build ends while the game plays.
			std::filesystem::copy_file(GetModuleFile(Version), File, std::filesystem::copy_options::overwrite_existing);
			Session->OnUpdate(Fixture.Scene, 0.1);
		}
		REQUIRE(Host.LoadModule(File));
	}
	CHECK(Log.Count("Counter V1 begins at Meter") == 2);
	CHECK(Log.Count("Counter V2 begins at Meter") == 1);

	CHECK(Host.GetClasses().Find("OldComponent") == nullptr);
	const std::optional<std::vector<FScriptField>> Fields = Host.GetClasses().Describe("Counter");
	REQUIRE(Fields.has_value());
	CHECK(*Fields == std::vector<FScriptField>{{"Step", int32(10)}, {"Label", std::string("Second")}});
	std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
	Session->OnUpdate(Fixture.Scene, 0.1);
	CHECK(GetLive(Host, Entity, "Count") == FDynamicValue(int32(10)));
}

TEST_CASE("A module that cannot be loaded leaves the one there is")
{
	const FModuleFolder Folder;
	FGameplayHost Host(true);
	REQUIRE(Host.LoadModule(GetModuleFile("CounterV1")));

	FScopedLogCapture Log;
	CHECK_FALSE(Host.LoadModule(Folder.Path / "Missing.dll"));
	CHECK(Log.Count("the file does not exist") == 1);
	CHECK_FALSE(Host.LoadModule(GetModuleFile("WrongEngine")));
	CHECK(Log.Count("compiled with another build of the engine, so it has to be compiled again") == 1);
	CHECK_FALSE(Host.LoadModule(GetModuleFile("NoModule")));
	CHECK(Log.Count("it is not a game module") == 1);
	const std::filesystem::path Text = Folder.Path / GetGameModulePath("Text").filename();
	std::ofstream(Text) << "This is no library";
	CHECK_FALSE(Host.LoadModule(Text));
	CHECK(Log.Messages.size() == 4);

	CHECK(Host.IsModuleLoaded());
	CHECK(Host.GetClasses().Find("OldComponent") != nullptr);
}

TEST_CASE("The copies modules are loaded from go with them")
{
	const std::filesystem::path Copies = std::filesystem::temp_directory_path() / "PolygonPounder" / "Modules";
	const size_t NumBefore = CountFiles(Copies);
	{
		std::string Error;
		const std::unique_ptr<FGameModule> Module = FGameModule::Load(GetModuleFile("CounterV1"), true, Error);
		REQUIRE_MESSAGE(Module != nullptr, Error);
		CHECK(CountFiles(Copies) == NumBefore + 1);
	}
	CHECK(CountFiles(Copies) == NumBefore);
}

TEST_CASE("The game's code cannot be replaced while a world runs it, and runs in one world at a time")
{
	FGameplayFixture Fixture;
	FGameplayHost Host(false);
	std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
	FScopedLogCapture Log;
	CHECK_THROWS(Host.LoadModule(GetModuleFile("CounterV1")));
	CHECK_THROWS(Fixture.Play(Host));
}

TEST_CASE("A session quits its loop when the game asks for it")
{
	FGameplayFixture Fixture;
	FGameplayHost Host(false);
	std::unique_ptr<FGameplaySessionSystem> Session = Fixture.Play(Host);
	CHECK_FALSE(Fixture.Loop.IsQuitRequested());
	Host.GetWorld()->QuitGame();
	CHECK(Fixture.Loop.IsQuitRequested());
}
