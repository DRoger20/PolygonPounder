#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** The folder of a project for what games write, which exports and version control leave out. */
constexpr const char* SavedFolderName = "Saved";

/** Where saved games go below the folder a game has for its files: <Folder>/Saved/SaveGames. */
std::filesystem::path MakeSaveGamesPath(const std::filesystem::path& Folder);

/** What a game saved: values by name. */
struct FSavedGame
{
	/** The class they are of, as the game's code names it; for who reads the file. */
	std::string ClassName;
	/** A JSON object. */
	FJson Values = FJson::object();
};

/**
 * A game's progress on disk: one file per slot, "<Slot>.save.json", in one folder. The game's code uses it through
 * UWorld::SaveGameToSlot (C++) and SaveGame (C#). Problems are logged.
 *
 *     { "Format": "PolygonPounderSave", "Version": 1, "Class": "MySaveGame", "Values": { "Coins": 12 } }
 */
class FSaveGameStore
{
public:
	static constexpr const char* FormatName = "PolygonPounderSave";
	static constexpr int32 FormatVersion = 1;
	static constexpr const char* FileExtension = ".save.json";

	/** The folder is made when the first game is saved. */
	explicit FSaveGameStore(std::filesystem::path InFolder);

	const std::filesystem::path& GetFolder() const { return Folder; }

	/**
	 * Why a slot cannot have this name, or an empty string if it can: it is part of a file's name on every system, so
	 * it has 1 to 64 letters (without accents), digits, spaces, "-" and "_", starts and ends with no space, and is no
	 * name that Windows keeps for devices. Some systems tell upper case from lower case and some do not: always write
	 * a slot the same way.
	 */
	static std::string CheckSlotName(std::string_view Slot);

	/** Saves a game, in place of what the slot had. */
	bool Save(std::string_view Slot, const FSavedGame& Game) const;

	/** What a slot has. Nothing for an empty slot, which is no problem, and for a file that cannot be read. */
	std::optional<FSavedGame> Load(std::string_view Slot) const;

	/**
	 * The same for the text of a whole document in the format above, for the game's C# code, which writes and reads it
	 * itself. The old file stays as it was until the new one is complete, so a crash or a full disk loses nothing that
	 * was saved before.
	 */
	bool SaveText(std::string_view Slot, std::string_view Text) const;
	std::optional<std::string> LoadText(std::string_view Slot) const;

	/** True if the slot has a file, whatever is in it. */
	bool Exists(std::string_view Slot) const;

	/** Empties a slot; false if it had nothing or the file cannot be deleted. */
	bool Delete(std::string_view Slot) const;

	/** The slots that have a file, sorted by name. */
	std::vector<std::string> GetSlots() const;

private:
	/** The slot's file, or an empty path after logging that it cannot be called this. */
	std::filesystem::path GetFile(std::string_view Slot) const;

	std::filesystem::path Folder;
};

/**
 * A game's name as a folder that every system accepts, for the folder of its saves: characters that not all of them
 * allow become "_". "Game" if nothing is left of it.
 */
std::string MakeFolderName(std::string_view Name);
