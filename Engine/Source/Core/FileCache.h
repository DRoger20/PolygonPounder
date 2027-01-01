#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <utility>

/**
 * What was read from files, for as long as somebody has it, and that of the last file until another one is asked for:
 * who loads a model asks for its meshes, textures and animations one after the other. For any number of threads at
 * once; one that asks for a file that another one is reading waits for it.
 */
template <typename T>
class TFileCache
{
public:
	/** Reads a file, or nothing after logging why. Called from every thread that asks. */
	using FRead = std::function<std::optional<T>(const std::filesystem::path& File)>;

	explicit TFileCache(FRead InRead) : ReadFile(std::move(InRead)) {}

	TFileCache(const TFileCache&) = delete;
	TFileCache& operator=(const TFileCache&) = delete;

	/** What is in the file as it is now; null if it cannot be read, which the next call tries again. */
	std::shared_ptr<const T> Find(const std::filesystem::path& File)
	{
		std::error_code Error;
		const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
		std::shared_ptr<FEntry> Entry;
		{
			const std::lock_guard<std::mutex> Lock(Mutex);
			std::erase_if(Entries, [](const auto& Each) { return Each.second.expired(); });
			std::weak_ptr<FEntry>& Known = Entries[File];
			Entry = Known.lock();
			if (!Entry || Entry->Time != Time)
			{
				Entry = std::make_shared<FEntry>();
				Entry->Time = Time;
				Known = Entry;
			}
			Last = Entry;
		}
		const std::lock_guard<std::mutex> Lock(Entry->Mutex);
		if (!Entry->Value)
		{
			Entry->Value = ReadFile(File);
		}
		return Entry->Value ? std::shared_ptr<const T>(Entry, &*Entry->Value) : nullptr;
	}

private:
	struct FEntry
	{
		std::mutex Mutex;
		std::filesystem::file_time_type Time;
		std::optional<T> Value;
	};

	FRead ReadFile;
	std::mutex Mutex;
	std::map<std::filesystem::path, std::weak_ptr<FEntry>> Entries;
	std::shared_ptr<FEntry> Last;
};
