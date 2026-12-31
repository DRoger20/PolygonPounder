#include "Core/SaveGameStore.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace
{
constexpr size_t MaxSlotNameLength = 64;

bool IsFileNameCharacter(char Character)
{
	return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
		   (Character >= '0' && Character <= '9') || Character == ' ' || Character == '-' || Character == '_';
}

/** The names Windows keeps for devices, also with an extension after them: CON, COM1 and so on. */
bool IsDeviceName(std::string_view Name)
{
	std::string Upper(Name);
	std::transform(
		Upper.begin(),
		Upper.end(),
		Upper.begin(),
		[](char Character)
		{ return Character >= 'a' && Character <= 'z' ? static_cast<char>(Character - 'a' + 'A') : Character; });
	constexpr std::array<std::string_view, 4> Devices = {"CON", "PRN", "AUX", "NUL"};
	const bool bPort = Upper.size() == 4 && (Upper.starts_with("COM") || Upper.starts_with("LPT")) &&
					   Upper.back() >= '1' && Upper.back() <= '9';
	return bPort || std::find(Devices.begin(), Devices.end(), Upper) != Devices.end();
}

/** Reads a save file's document into OutGame; returns what is wrong with it, or an empty string. */
std::string ReadSavedGame(const FJson& Document, FSavedGame& OutGame)
{
	if (!Document.is_object())
	{
		return "it holds no JSON object";
	}
	const auto Format = Document.find("Format");
	if (Format == Document.end() || !Format->is_string() || *Format != FSaveGameStore::FormatName)
	{
		return std::string("\"Format\" is not \"") + FSaveGameStore::FormatName + "\"";
	}
	const auto Version = Document.find("Version");
	if (Version == Document.end() || !Version->is_number_integer() || Version->get<int64>() < 1 ||
		Version->get<int64>() > FSaveGameStore::FormatVersion)
	{
		return "its version is not one this engine reads (up to " + std::to_string(FSaveGameStore::FormatVersion) + ")";
	}
	const auto Values = Document.find("Values");
	if (Values == Document.end() || !Values->is_object())
	{
		return "it has no \"Values\"";
	}
	const auto Class = Document.find("Class");
	OutGame.ClassName = Class != Document.end() && Class->is_string() ? Class->get<std::string>() : std::string();
	OutGame.Values = *Values;
	return {};
}
} // namespace

FSaveGameStore::FSaveGameStore(std::filesystem::path InFolder) : Folder(std::move(InFolder)) {}

std::string FSaveGameStore::CheckSlotName(std::string_view Slot)
{
	const std::string Quoted = "\"" + std::string(Slot) + "\"";
	if (Slot.empty() || Slot.size() > MaxSlotNameLength)
	{
		return "a slot's name has 1 to " + std::to_string(MaxSlotNameLength) + " characters";
	}
	if (!std::all_of(Slot.begin(), Slot.end(), IsFileNameCharacter) || Slot.front() == ' ' || Slot.back() == ' ')
	{
		return Quoted + " is no name for a slot: letters without accents, digits, \"-\", \"_\" and spaces between them";
	}
	if (IsDeviceName(Slot))
	{
		return Quoted + " is a name that Windows keeps for a device";
	}
	return {};
}

std::filesystem::path FSaveGameStore::GetFile(std::string_view Slot) const
{
	if (const std::string Problem = CheckSlotName(Slot); !Problem.empty())
	{
		PP_LOG(SaveGame, Error, "There can be no such slot: %s", Problem.c_str());
		return {};
	}
	return Folder / PathFromUtf8(std::string(Slot) + FileExtension);
}

bool FSaveGameStore::Save(std::string_view Slot, const FSavedGame& Game) const
{
	const FJson Document{
		{"Format", FormatName}, {"Version", FormatVersion}, {"Class", Game.ClassName}, {"Values", Game.Values}};
	return SaveText(Slot, WriteJson(Document) + "\n");
}

bool FSaveGameStore::SaveText(std::string_view Slot, std::string_view Text) const
{
	const std::filesystem::path File = GetFile(Slot);
	if (File.empty())
	{
		return false;
	}
	std::filesystem::path Unfinished = File;
	Unfinished += ".tmp";
	std::error_code Error;
	std::filesystem::create_directories(Folder, Error);
	std::ofstream Stream(Unfinished, std::ios::binary | std::ios::trunc);
	Stream.write(Text.data(), static_cast<std::streamsize>(Text.size()));
	// Closed before it is moved, which Windows needs, and which writes the last of it.
	Stream.close();
	if (!Stream)
	{
		PP_LOG(SaveGame, Error, "Cannot save the game: %s cannot be written", PathToUtf8(Unfinished).c_str());
		std::filesystem::remove(Unfinished, Error);
		return false;
	}
	std::filesystem::rename(Unfinished, File, Error);
	if (Error)
	{
		PP_LOG(SaveGame,
			   Error,
			   "Cannot save the game: %s cannot be replaced: %s",
			   PathToUtf8(File).c_str(),
			   Error.message().c_str());
		std::filesystem::remove(Unfinished, Error);
		return false;
	}
	return true;
}

std::optional<FSavedGame> FSaveGameStore::Load(std::string_view Slot) const
{
	const std::optional<std::string> Text = LoadText(Slot);
	if (!Text)
	{
		return std::nullopt;
	}
	std::string Problem;
	FSavedGame Game;
	if (const std::optional<FJson> Document = ParseJson(*Text, &Problem))
	{
		Problem = ReadSavedGame(*Document, Game);
	}
	if (!Problem.empty())
	{
		PP_LOG(
			SaveGame, Error, "Cannot load the saved game %s: %s", PathToUtf8(GetFile(Slot)).c_str(), Problem.c_str());
		return std::nullopt;
	}
	return Game;
}

std::optional<std::string> FSaveGameStore::LoadText(std::string_view Slot) const
{
	const std::filesystem::path File = GetFile(Slot);
	std::error_code Error;
	if (File.empty() || !std::filesystem::exists(File, Error))
	{
		return std::nullopt;
	}
	std::ifstream Stream(File, std::ios::binary);
	std::string Text{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
	if (!Stream.is_open() || Stream.bad())
	{
		PP_LOG(SaveGame, Error, "Cannot read the saved game %s", PathToUtf8(File).c_str());
		return std::nullopt;
	}
	return Text;
}

bool FSaveGameStore::Exists(std::string_view Slot) const
{
	const std::filesystem::path File = GetFile(Slot);
	std::error_code Error;
	return !File.empty() && std::filesystem::is_regular_file(File, Error);
}

bool FSaveGameStore::Delete(std::string_view Slot) const
{
	if (!Exists(Slot))
	{
		return false;
	}
	const std::filesystem::path File = GetFile(Slot);
	std::error_code Error;
	if (!std::filesystem::remove(File, Error))
	{
		PP_LOG(
			SaveGame, Error, "Cannot delete the saved game %s: %s", PathToUtf8(File).c_str(), Error.message().c_str());
		return false;
	}
	return true;
}

std::vector<std::string> FSaveGameStore::GetSlots() const
{
	std::vector<std::string> Slots;
	std::error_code Error;
	for (auto It = std::filesystem::directory_iterator(Folder, Error);
		 !Error && It != std::filesystem::directory_iterator();
		 It.increment(Error))
	{
		std::string Name = PathToUtf8(It->path().filename());
		std::error_code TypeError;
		if (!Name.ends_with(FileExtension) || !std::filesystem::is_regular_file(It->path(), TypeError))
		{
			continue;
		}
		Name.resize(Name.size() - std::string_view(FileExtension).size());
		if (CheckSlotName(Name).empty())
		{
			Slots.push_back(std::move(Name));
		}
	}
	std::sort(Slots.begin(), Slots.end());
	return Slots;
}

std::filesystem::path MakeSaveGamesPath(const std::filesystem::path& Folder)
{
	return Folder / SavedFolderName / "SaveGames";
}

std::string MakeFolderName(std::string_view Name)
{
	std::string Result(Name.substr(0, MaxSlotNameLength));
	std::replace_if(Result.begin(), Result.end(), [](char Character) { return !IsFileNameCharacter(Character); }, '_');
	const size_t First = Result.find_first_not_of(' ');
	if (First == std::string::npos)
	{
		return "Game";
	}
	Result = Result.substr(First, Result.find_last_not_of(' ') - First + 1);
	return IsDeviceName(Result) ? Result + "_" : Result;
}
