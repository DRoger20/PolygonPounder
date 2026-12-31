#include "Core/SaveGameStore.h"
#include "LogCapture.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace
{
/** A store in a folder that is removed before and after the test, and does not exist until something is saved. */
struct FStoreFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_save_games";
	FSaveGameStore Store{MakeSaveGamesPath(Root)};

	FStoreFixture() { std::filesystem::remove_all(Root); }
	~FStoreFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FStoreFixture(const FStoreFixture&) = delete;
	FStoreFixture& operator=(const FStoreFixture&) = delete;

	void Write(const char* FileName, const std::string& Text) const
	{
		std::filesystem::create_directories(Store.GetFolder());
		std::ofstream(Store.GetFolder() / FileName, std::ios::binary) << Text;
	}

	size_t CountFiles() const
	{
		size_t Count = 0;
		for ([[maybe_unused]] const auto& Entry : std::filesystem::directory_iterator(Store.GetFolder()))
		{
			++Count;
		}
		return Count;
	}
};
} // namespace

TEST_CASE("Saved games are files in the store's folder, one per slot, and load as they were saved")
{
	const FStoreFixture Fixture;
	const FSaveGameStore& Store = Fixture.Store;
	CHECK(Store.GetFolder() == Fixture.Root / "Saved" / "SaveGames");
	{
		// An empty slot is no problem, and nothing is made by asking.
		FScopedLogCapture Log;
		CHECK_FALSE(Store.Load("Slot 1").has_value());
		CHECK_FALSE(Store.LoadText("Slot 1").has_value());
		CHECK_FALSE(Store.Exists("Slot 1"));
		CHECK_FALSE(Store.Delete("Slot 1"));
		CHECK(Store.GetSlots().empty());
		CHECK(Log.Messages.empty());
		CHECK_FALSE(std::filesystem::exists(Fixture.Root));
	}

	const FSavedGame Game{"Progress", FJson{{"Coins", 12}, {"Level", "Höhle"}}};
	REQUIRE(Store.Save("Slot 1", Game));
	REQUIRE(Store.Save("auto_save-2", FSavedGame{}));
	CHECK(Store.Exists("Slot 1"));
	CHECK(Store.GetSlots() == std::vector<std::string>{"Slot 1", "auto_save-2"});
	CHECK(std::filesystem::exists(Store.GetFolder() / "Slot 1.save.json"));
	std::optional<FSavedGame> Loaded = Store.Load("Slot 1");
	REQUIRE(Loaded.has_value());
	CHECK(Loaded->ClassName == "Progress");
	CHECK(Loaded->Values == Game.Values);

	// Saving again takes the place of what was there, and leaves no other files behind.
	REQUIRE(Store.Save("Slot 1", FSavedGame{"Progress", FJson{{"Coins", 13}}}));
	Loaded = Store.Load("Slot 1");
	REQUIRE(Loaded.has_value());
	CHECK(Loaded->Values == FJson{{"Coins", 13}});
	CHECK(Fixture.CountFiles() == 2);

	CHECK(Store.Delete("Slot 1"));
	CHECK_FALSE(Store.Exists("Slot 1"));
	CHECK_FALSE(Store.Delete("Slot 1"));
	CHECK(Store.GetSlots() == std::vector<std::string>{"auto_save-2"});
}

TEST_CASE("Texts are saved as they are")
{
	const FStoreFixture Fixture;
	const std::string Text = "{\n\t\"a\": \"ü\"\r\n}";
	REQUIRE(Fixture.Store.SaveText("Text", Text));
	CHECK(Fixture.Store.LoadText("Text") == Text);
	REQUIRE(Fixture.Store.SaveText("Text", ""));
	CHECK(Fixture.Store.LoadText("Text") == std::string());
}

TEST_CASE("Slots have names that can be a file's on every system")
{
	for (const char* Name : {"A", "Slot 1", "auto_save-2", "COM", "COM0", "Console", "CON 1"})
	{
		CHECK_MESSAGE(FSaveGameStore::CheckSlotName(Name).empty(), Name);
	}
	CHECK(FSaveGameStore::CheckSlotName(std::string(64, 'x')).empty());
	CHECK_FALSE(FSaveGameStore::CheckSlotName(std::string(65, 'x')).empty());
	const FStoreFixture Fixture;
	FScopedLogCapture Log;
	int32 NumErrors = 0;
	for (const char* Name :
		 {"", " ", " A", "A ", "../A", "A/B", "A\\B", "A.B", "C:A", "Höhle", "A\n", "con", "NUL", "Com1", "LPT9"})
	{
		CAPTURE(Name);
		CHECK_FALSE(FSaveGameStore::CheckSlotName(Name).empty());
		CHECK_FALSE(Fixture.Store.Save(Name, FSavedGame{}));
		CHECK_FALSE(Fixture.Store.Load(Name).has_value());
		CHECK_FALSE(Fixture.Store.Exists(Name));
		CHECK_FALSE(Fixture.Store.Delete(Name));
		NumErrors += 4;
	}
	CHECK(Log.Count("There can be no such slot: ") == NumErrors);
	CHECK_FALSE(std::filesystem::exists(Fixture.Root));
}

TEST_CASE("Files that are no saved games are refused with the reason, and not listed if no slot is called so")
{
	const FStoreFixture Fixture;
	const std::vector<std::pair<const char*, const char*>> Files = {
		{"{ nonsense", "Cannot load the saved game"},
		{"[]", "it holds no JSON object"},
		{R"({ "Values": {} })", "\"Format\" is not \"PolygonPounderSave\""},
		{R"({ "Format": "PolygonPounderSave", "Values": {} })", "its version is not one this engine reads (up to 1)"},
		{R"({ "Format": "PolygonPounderSave", "Version": 2, "Values": {} })", "its version is not one"},
		{R"({ "Format": "PolygonPounderSave", "Version": 1, "Values": [] })", "it has no \"Values\""}};
	for (const auto& [Text, Reason] : Files)
	{
		CAPTURE(Text);
		Fixture.Write("Slot.save.json", Text);
		FScopedLogCapture Log;
		CHECK_FALSE(Fixture.Store.Load("Slot").has_value());
		CHECK(Log.Messages.size() == 1);
		CHECK(Log.Count(Reason) == 1);
	}

	// A class is not needed to read the values.
	Fixture.Write("Slot.save.json", R"({ "Format": "PolygonPounderSave", "Version": 1, "Values": { "A": 1 } })");
	const std::optional<FSavedGame> Loaded = Fixture.Store.Load("Slot");
	REQUIRE(Loaded.has_value());
	CHECK(Loaded->ClassName.empty());
	CHECK(Loaded->Values == FJson{{"A", 1}});

	Fixture.Write("notes.txt", "");
	Fixture.Write("bad.name.save.json", "");
	Fixture.Write("Slot.save.json.tmp", "");
	std::filesystem::create_directories(Fixture.Store.GetFolder() / "Folder.save.json");
	CHECK(Fixture.Store.GetSlots() == std::vector<std::string>{"Slot"});
}

TEST_CASE("A game that cannot be written is said, and leaves nothing behind")
{
	const FStoreFixture Fixture;
	// A file where the folder should be.
	std::filesystem::create_directories(Fixture.Root);
	std::ofstream(Fixture.Root / "Saved") << "in the way";
	FScopedLogCapture Log;
	CHECK_FALSE(Fixture.Store.Save("Slot", FSavedGame{}));
	CHECK(Log.Count("Cannot save the game: ") == 1);

	// A folder where the file should be stays.
	std::filesystem::remove(Fixture.Root / "Saved");
	std::filesystem::create_directories(Fixture.Store.GetFolder() / "Slot.save.json" / "inside");
	CHECK_FALSE(Fixture.Store.Save("Slot", FSavedGame{}));
	CHECK(Log.Count("cannot be replaced") == 1);
	CHECK(Fixture.CountFiles() == 1);
}

TEST_CASE("A game's folder is named after it as far as systems allow")
{
	CHECK(MakeFolderName("Coin Hunt 2") == "Coin Hunt 2");
	CHECK(MakeFolderName("  What? ") == "What_");
	CHECK(MakeFolderName("../Up") == "___Up");
	CHECK(MakeFolderName("nul") == "nul_");
	CHECK(MakeFolderName("") == "Game");
	CHECK(MakeFolderName("   ") == "Game");
	CHECK(MakeFolderName(std::string(100, 'x')).size() == 64);
}
