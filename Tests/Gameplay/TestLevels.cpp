#include "../LogCapture.h"
#include "Core/Components.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{
/** A world with what a session gives it to change levels. */
struct FLevelFixture : FWorldFixture
{
	/** Made by its class, as the host makes it. */
	std::unique_ptr<UObject> Owned = UTestGameInstance::StaticClass()->CreateObject();
	UTestGameInstance& GameInstance = *Cast<UTestGameInstance>(Owned.get());
	std::vector<std::string> Opened;
	int32 NumRestarts = 0;
	bool bChanging = false;

	FLevelFixture()
	{
		Desc.GameInstance = &GameInstance;
		Desc.LevelPath = "Scenes/One.scene.json";
		Desc.OpenLevel = [this](std::string_view Path)
		{
			Opened.emplace_back(Path);
			return true;
		};
		Desc.RestartLevel = [this]()
		{
			++NumRestarts;
			return true;
		};
		Desc.IsChangingLevel = [this]() { return bChanging; };
	}
	/** The world goes before what it was given. */
	~FLevelFixture() { World.reset(); }
	FLevelFixture(const FLevelFixture&) = delete;
	FLevelFixture& operator=(const FLevelFixture&) = delete;

	/** Ends the world as a session does for the next level, or with the game. */
	void End(bool bForAnotherLevel)
	{
		bChanging = bForAnotherLevel;
		World.reset();
		bChanging = false;
	}
};

size_t IndexOf(const std::vector<std::string>& Events, const std::string& Event)
{
	return static_cast<size_t>(std::find(Events.begin(), Events.end(), Event) - Events.begin());
}
} // namespace

TEST_CASE("Gameplay code opens levels and starts them anew through whoever runs the world")
{
	FLevelFixture Fixture;
	Fixture.Start();
	CHECK(Fixture.World->GetCurrentLevelPath() == "Scenes/One.scene.json");
	CHECK(Fixture.World->OpenLevel("Scenes/Two.scene.json"));
	CHECK(Fixture.World->RestartLevel());
	CHECK(Fixture.Opened == std::vector<std::string>{"Scenes/Two.scene.json"});
	CHECK(Fixture.NumRestarts == 1);
	CHECK_FALSE(Fixture.World->IsChangingLevel());
}

TEST_CASE("Gameplay code has levels read before it opens them, and a loading scene asks how far that is")
{
	FLevelFixture Fixture;
	std::vector<std::string> Preloaded;
	Fixture.Desc.PreloadLevel = [&Preloaded](std::string_view Path)
	{
		Preloaded.emplace_back(Path);
		return true;
	};
	Fixture.Desc.GetPreloadProgress = [&Preloaded](std::string_view Path)
	{ return std::find(Preloaded.begin(), Preloaded.end(), Path) != Preloaded.end() ? 0.5f : 0.0f; };
	Fixture.Desc.GetLoadingProgress = []() { return 0.25f; };
	Fixture.Start();
	CHECK(Fixture.World->GetPreloadProgress("Scenes/Two.scene.json") == 0.0f);
	CHECK(Fixture.World->PreloadLevel("Scenes/Two.scene.json"));
	CHECK(Fixture.World->GetPreloadProgress("Scenes/Two.scene.json") == 0.5f);
	CHECK(Fixture.World->GetLoadingProgress() == 0.25f);
	CHECK(Fixture.Opened.empty());
}

TEST_CASE("A world that nothing runs says that it cannot change its level")
{
	FWorldFixture Fixture;
	Fixture.Start();
	FScopedLogCapture Log;
	CHECK_FALSE(Fixture.World->OpenLevel("Scenes/Two.scene.json"));
	CHECK(Log.Count("Cannot open the level 'Scenes/Two.scene.json': nothing runs this world to change it") == 1);
	CHECK_FALSE(Fixture.World->RestartLevel());
	CHECK(Log.Count("Cannot start the level anew: nothing runs this world") == 1);
	CHECK_FALSE(Fixture.World->PreloadLevel("Scenes/Two.scene.json"));
	CHECK(Log.Count("Cannot read the level 'Scenes/Two.scene.json' in the background") == 1);
	CHECK(Fixture.World->GetPreloadProgress("Scenes/Two.scene.json") == 0.0f);
	CHECK(Fixture.World->GetLoadingProgress() == 1.0f);
	CHECK(Fixture.World->GetCurrentLevelPath().empty());
	CHECK(Fixture.World->GetGameInstance() == nullptr);
}

TEST_CASE("What ends hears whether another level follows, and has no say in which")
{
	FLevelFixture Fixture;
	const FEntity Door = Fixture.AddEntity("Door", {{"TestActor", {}}, {"RecorderComponent", {}}});
	for (const bool bForAnotherLevel : {true, false})
	{
		CAPTURE(bForAnotherLevel);
		Fixture.Start();
		Fixture.Tick();
		bool bOpened = true;
		Fixture.Get(Door)->OnEndPlay = [&bOpened](ATestActor& Actor)
		{ bOpened = Actor.GetWorld()->OpenLevel("Scenes/Two.scene.json") || Actor.GetWorld()->RestartLevel(); };
		TakeGameplayEvents();
		FScopedLogCapture Log;
		Fixture.End(bForAnotherLevel);
		CHECK_FALSE(bOpened);
		CHECK(Log.Count("the one that plays is ending already") == 1);
		CHECK(Log.Count("Cannot start the level anew: it is ending already") == 1);
		const std::vector<std::string> Events = TakeGameplayEvents();
		const std::string Reason = bForAnotherLevel ? "LevelTransition" : "Quit";
		CHECK(IndexOf(Events, "Door EndPlay " + Reason) < Events.size());
		CHECK(IndexOf(Events, "Door RecorderComponent.EndPlay " + Reason) < Events.size());
	}
	CHECK(Fixture.Opened.empty());
	CHECK(Fixture.NumRestarts == 0);
}

TEST_CASE("The game instance starts before the first level and ends after the last")
{
	FLevelFixture Fixture;
	Fixture.Desc.GameMode = "TestGameMode";
	const FEntity Door = Fixture.AddEntity("Door", {{"TestActor", {}}});
	Fixture.Start();
	CHECK(Fixture.GameInstance.GetWorld() == Fixture.World.get());
	CHECK(TakeGameplayEvents().empty());
	Fixture.Tick();
	std::vector<std::string> Events = TakeGameplayEvents();
	REQUIRE_FALSE(Events.empty());
	CHECK(Events.front() == "GameInstance Init Scenes/One.scene.json");
	CHECK(Fixture.World->GetGameInstance<UTestGameInstance>() == &Fixture.GameInstance);
	CHECK(Fixture.World->GetGameInstance() == &Fixture.GameInstance);
	CHECK(Fixture.Get(Door)->GetGameInstance<UTestGameInstance>() == &Fixture.GameInstance);
	Fixture.Get(Door)->GetGameInstance<UTestGameInstance>()->Score = 5;
	Fixture.GameInstance.Hero = Fixture.Get(Door);

	Fixture.End(true);
	Events = TakeGameplayEvents();
	CHECK(IndexOf(Events, "Door EndPlay LevelTransition") < Events.size());
	CHECK(IndexOf(Events, "GameInstance Shutdown Scenes/One.scene.json") == Events.size());
	// It stays, but not what it knew of the level.
	CHECK(Fixture.GameInstance.Score == 5);
	CHECK(Fixture.GameInstance.Hero == nullptr);
	CHECK(Fixture.GameInstance.GetWorld() == nullptr);

	Fixture.Desc.LevelPath = "Scenes/Two.scene.json";
	Fixture.Start();
	Fixture.Tick();
	Events = TakeGameplayEvents();
	CHECK(IndexOf(Events, "GameInstance Init Scenes/Two.scene.json") == Events.size());
	CHECK(Fixture.Get(Door)->GetGameInstance<UTestGameInstance>()->Score == 5);

	// A pointer to what goes while the level plays becomes null at once.
	Fixture.GameInstance.Hero = Fixture.Get(Door);
	Fixture.Get(Door)->Destroy();
	Fixture.Tick();
	CHECK(Fixture.GameInstance.Hero == nullptr);

	Fixture.End(false);
	Events = TakeGameplayEvents();
	REQUIRE_FALSE(Events.empty());
	CHECK(Events.back() == "GameInstance Shutdown Scenes/Two.scene.json");
	CHECK(Fixture.GameInstance.GetWorld() == nullptr);
}

TEST_CASE("A game instance of a world that never ran neither starts nor ends")
{
	FLevelFixture Fixture;
	Fixture.Start();
	Fixture.End(false);
	CHECK(TakeGameplayEvents().empty());
}

TEST_CASE("A scene's world settings have rules of its own, or none")
{
	FLevelFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	const auto GetGameMode = [&Fixture]()
	{
		Fixture.Start();
		Fixture.Tick();
		const AGameModeBase* GameMode = Fixture.World->GetAuthGameMode();
		std::string Name = GameMode != nullptr ? GameMode->GetClass()->GetName() : std::string();
		Fixture.End(false);
		return Name;
	};
	CHECK(GetGameMode() == "GameModeBase");

	// Without a class, the project's stays.
	const FEntity Entity = Fixture.Scene.CreateEntity("World Settings");
	Fixture.Scene.GetRegistry().AddComponent<FWorldSettingsComponent>(Entity);
	const auto SetGameMode = [&Fixture, Entity](const char* Name)
	{ Fixture.Scene.GetRegistry().GetComponent<FWorldSettingsComponent>(Entity).GameMode = Name; };
	CHECK(GetGameMode() == "GameModeBase");
	SetGameMode("TestGameMode");
	CHECK(GetGameMode() == "TestGameMode");
	SetGameMode("None");
	CHECK(GetGameMode().empty());

	// The first in the scene counts.
	const FEntity Second = Fixture.Scene.CreateEntity("More World Settings");
	Fixture.Scene.GetRegistry().AddComponent<FWorldSettingsComponent>(Second).GameMode = "TestGameMode";
	CHECK(GetGameMode().empty());

	FScopedLogCapture Log;
	SetGameMode("TestActor");
	CHECK(GetGameMode().empty());
	CHECK(Log.Count("The game mode TestActor is ") == 1);
}
