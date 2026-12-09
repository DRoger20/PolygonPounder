#include "Core/FileWatcher.h"

#include <system_error>

FFileWatcher::FFileWatcher(std::vector<std::filesystem::path> InFiles) : Files(std::move(InFiles))
{
	Reported = ReadStamps();
}

bool FFileWatcher::Poll()
{
	FStamps Current = ReadStamps();
	if (Current == Reported)
	{
		Pending.clear();
		return false;
	}
	if (Current != Pending)
	{
		// Changed, but maybe still being written: wait for the next poll to see the same state.
		Pending = std::move(Current);
		return false;
	}
	Reported = std::move(Current);
	Pending.clear();
	return true;
}

void FFileWatcher::Reset()
{
	Reported = ReadStamps();
	Pending.clear();
}

FFileWatcher::FStamps FFileWatcher::ReadStamps() const
{
	FStamps Stamps;
	Stamps.reserve(Files.size());
	for (const std::filesystem::path& File : Files)
	{
		// A missing file reads as the earliest time, so appearing and disappearing are changes too.
		std::error_code Error;
		const std::filesystem::file_time_type Stamp = std::filesystem::last_write_time(File, Error);
		Stamps.push_back(Error ? std::filesystem::file_time_type::min() : Stamp);
	}
	return Stamps;
}
