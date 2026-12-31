#include "../LogCapture.h"
#include "Core/SaveGameStore.h"
#include "Core/SceneSerializer.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace
{
/** Knows one mesh. */
class FOneMesh final : public IAssetResolver
{
public:
	std::string GetAssetPath(EAssetType Type, uint32 AssetId) const override
	{
		return Type == EAssetType::Mesh && AssetId == 4 ? "Models/Hat.fbx" : "";
	}

	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override
	{
		return Type == EAssetType::Mesh && Path == "Models/Hat.fbx" ? 4 : InvalidAssetId;
	}
};

/** A world with a place for saved games, removed afterwards. */
struct FSaveFixture : FWorldFixture
{
	std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_world_saves";
	FSaveGameStore Store{Folder};
	FOneMesh Assets;

	FSaveFixture()
	{
		std::filesystem::remove_all(Folder);
		Desc.SaveGames = &Store;
		Desc.Assets = &Assets;
		Start();
	}
	~FSaveFixture()
	{
		World.reset();
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	}
	FSaveFixture(const FSaveFixture&) = delete;
	FSaveFixture& operator=(const FSaveFixture&) = delete;

	void Write(const char* ClassName, const char* Values) const
	{
		REQUIRE(Store.Save("Slot", FSavedGame{ClassName, *ParseJson(Values)}));
	}
};
} // namespace

TEST_CASE("A save game comes back with every property as it was saved")
{
	FSaveFixture Fixture;
	const TUniquePtr<UTestSaveGame> Saved = CreateSaveGameObject<UTestSaveGame>();
	REQUIRE(Saved != nullptr);
	CHECK(Saved->GetClass() == UTestSaveGame::StaticClass());
	Saved->bWon = true;
	Saved->Coins = -12;
	Saved->Seed = 4000000000u;
	Saved->Health = 0.1f;
	Saved->Place = FVector(1.5f, -2.0f, 3.25f);
	Saved->Facing = FRotator(10.0f, 90.0f, 0.0f);
	Saved->Level = "Scenes/Höhle.scene.json";
	Saved->Hat = FMeshAsset(4);
	Saved->Companion = ADerivedActor::StaticClass();
	Saved->Times = {3, 1, 2};
	Saved->Doors = {true, false, true};
	Saved->Names = {"Ann", ""};
	Saved->Path = {FVector(1.0f), FVector(2.0f)};
	Saved->Party = {ADerivedActor::StaticClass(), nullptr};
	Saved->NumLoaded = 9;
	{
		// What cannot be saved was not set, but its kind is said all the same, once.
		FScopedLogCapture Log;
		CHECK(Fixture.World->SaveGameToSlot(*Saved, "Slot"));
		CHECK(Fixture.World->SaveGameToSlot(*Saved, "Slot"));
		CHECK(Log.Messages.size() == 3);
		CHECK(Log.Count("TestSaveGame's Marker is not saved: ") == 1);
		CHECK(Log.Count("TestSaveGame's Hero is not saved: ") == 1);
		CHECK(Log.Count("TestSaveGame's Markers is not saved: ") == 1);
	}
	CHECK(Fixture.World->DoesSaveGameExist("Slot"));
	CHECK(Fixture.World->GetSaveGameSlots() == TArray<FString>{"Slot"});

	const std::optional<FSavedGame> File = Fixture.Store.Load("Slot");
	REQUIRE(File.has_value());
	CHECK(File->ClassName == "TestSaveGame");
	// Readable by who looks into it: assets are paths and classes names.
	CHECK(File->Values["Hat"] == "Models/Hat.fbx");
	CHECK(File->Values["Companion"] == "DerivedActor");
	CHECK(File->Values["Won"] == true);
	CHECK_FALSE(File->Values.contains("NumLoaded"));
	CHECK_FALSE(File->Values.contains("Marker"));
	CHECK_FALSE(File->Values.contains("Hero"));

	FScopedLogCapture Log;
	const TUniquePtr<UTestSaveGame> Loaded = Fixture.World->LoadGameFromSlot<UTestSaveGame>("Slot");
	REQUIRE(Loaded != nullptr);
	CHECK(Log.Messages.empty());
	CHECK(Loaded->bWon);
	CHECK(Loaded->Coins == -12);
	CHECK(Loaded->Seed == 4000000000u);
	CHECK(Loaded->Health == 0.1f);
	CHECK(Loaded->Place == Saved->Place);
	CHECK(Loaded->Facing.Yaw == doctest::Approx(90.0f));
	CHECK(Loaded->Facing.Pitch == doctest::Approx(10.0f));
	CHECK(Loaded->Level == Saved->Level);
	CHECK(Loaded->Hat == Saved->Hat);
	CHECK(Loaded->Companion.Get() == ADerivedActor::StaticClass());
	CHECK(Loaded->Times == Saved->Times);
	CHECK(Loaded->Doors == Saved->Doors);
	CHECK(Loaded->Names == Saved->Names);
	CHECK(Loaded->Path == Saved->Path);
	REQUIRE(Loaded->Party.size() == 2);
	CHECK(Loaded->Party[0].Get() == ADerivedActor::StaticClass());
	CHECK(Loaded->Party[1].Get() == nullptr);
	CHECK(Loaded->NumLoaded == 5);

	CHECK(Fixture.World->DeleteGameInSlot("Slot"));
	CHECK_FALSE(Fixture.World->DoesSaveGameExist("Slot"));
	CHECK(Fixture.World->LoadGameFromSlot<UTestSaveGame>("Slot") == nullptr);
	CHECK(Log.Messages.empty());
}

TEST_CASE("A save game of an older version of its class keeps what still fits")
{
	FSaveFixture Fixture;
	Fixture.Write("TestSaveGame", R"({ "Coins": "many", "Gone": [1], "Health": 50, "Place": [1, 2],
		"Times": [1, "two"], "Doors": true, "NumLoaded": 8, "Hat": "Models/Missing.fbx", "Companion": "OldActor",
		"Names": ["Ann"], "Party": ["TestActor", "OldActor"], "Hero": 3, "Marker": 5 })");
	FScopedLogCapture Log;
	const TUniquePtr<UTestSaveGame> Loaded = Fixture.World->LoadGameFromSlot<UTestSaveGame>("Slot");
	REQUIRE(Loaded != nullptr);
	CHECK(Loaded->Health == 50.0f);
	CHECK(Loaded->Names == TArray<FString>{"Ann"});
	// What does not fit stays as the class has it.
	CHECK(Loaded->Coins == 1);
	CHECK(Loaded->Place == FVector(0.0f));
	CHECK(Loaded->Times.empty());
	CHECK(Loaded->Doors.empty());
	CHECK(Loaded->NumLoaded == 5);
	CHECK(Loaded->Companion.Get() == nullptr);
	CHECK(Loaded->Party.empty());
	CHECK(Loaded->Marker.IsNull());
	for (const std::string Name : {"Coins", "Place", "Times", "Doors", "Hat", "Companion", "Party"})
	{
		CHECK_MESSAGE(Log.Count("The game in 'Slot' has a " + Name + " that is not used: ") == 1, Name);
	}
	// Nothing is said of what is not there any more, or never was saved.
	CHECK(Log.Messages.size() == 7);
}

TEST_CASE("A saved game loads as the class it was saved as, if that is what the game asks for")
{
	FSaveFixture Fixture;
	const TUniquePtr<UDerivedSaveGame> Derived = CreateSaveGameObject<UDerivedSaveGame>();
	Derived->Gems = 4;
	Derived->Coins = 6;
	{
		FScopedLogCapture Quiet;
		REQUIRE(Fixture.World->SaveGameToSlot(*Derived, "Slot"));
	}
	const TUniquePtr<UTestSaveGame> Loaded = Fixture.World->LoadGameFromSlot<UTestSaveGame>("Slot");
	REQUIRE(Loaded != nullptr);
	CHECK(Loaded->GetClass() == UDerivedSaveGame::StaticClass());
	CHECK(Loaded->Coins == 6);
	REQUIRE(Cast<UDerivedSaveGame>(Loaded.get()) != nullptr);
	CHECK(Cast<UDerivedSaveGame>(Loaded.get())->Gems == 4);

	FScopedLogCapture Log;
	CHECK(Fixture.World->LoadGameFromSlot<UOtherSaveGame>("Slot") == nullptr);
	CHECK(Log.Count("Cannot load the game in 'Slot': it is a DerivedSaveGame, not a OtherSaveGame") == 1);
	// A class that is gone may have been renamed to the one asked for.
	Fixture.Write("OldName", R"({ "Coins": 3 })");
	const TUniquePtr<UOtherSaveGame> Renamed = Fixture.World->LoadGameFromSlot<UOtherSaveGame>("Slot");
	REQUIRE(Renamed != nullptr);
	CHECK(Renamed->Coins == 3);
	// Another kind of class cannot be asked for, whatever the file says.
	Fixture.Write("TestActor", "{}");
	CHECK(Fixture.World->LoadGameFromSlot("Slot", ATestActor::StaticClass()) == nullptr);
	CHECK(Log.Count("TestActor is no class of save games that can be made") == 1);
}

TEST_CASE("Without a place for saved games nothing is saved, and a save game needs its class")
{
	FWorldFixture Fixture;
	Fixture.Start();
	FScopedLogCapture Log;
	const TUniquePtr<UOtherSaveGame> SaveGame = CreateSaveGameObject<UOtherSaveGame>();
	CHECK_FALSE(Fixture.World->SaveGameToSlot(*SaveGame, "Slot"));
	CHECK(Log.Count("Cannot save the game to 'Slot': the world has no place for saved games") == 1);
	CHECK(Fixture.World->LoadGameFromSlot<UOtherSaveGame>("Slot") == nullptr);
	CHECK_FALSE(Fixture.World->DoesSaveGameExist("Slot"));
	CHECK_FALSE(Fixture.World->DeleteGameInSlot("Slot"));
	CHECK(Fixture.World->GetSaveGameSlots().empty());
	CHECK(Log.Messages.size() == 1);

	FSaveFixture Saves;
	CHECK_FALSE(Saves.World->SaveGameToSlot(*SaveGame, "No/Slot"));
	const UOtherSaveGame Bare;
	CHECK_FALSE(Saves.World->SaveGameToSlot(Bare, "Slot"));
	CHECK(Log.Count("the save game was not made by CreateSaveGameObject") == 1);
	CHECK(Saves.World->GetSaveGameSlots().empty());
}
