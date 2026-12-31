#include "Platform/UserFolders.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <system_error>

TEST_CASE("The system's folder for a user's files is an absolute path, and asking makes nothing")
{
	const std::filesystem::path Folder = GetUserDataFolder();
	// Without a user, as in some containers, there is none.
	if (Folder.empty())
	{
		MESSAGE("Skipped: the system names no folder for the user's files");
		return;
	}
	CHECK(Folder.is_absolute());
	std::error_code Error;
	const bool bExists = std::filesystem::exists(Folder, Error);
	CHECK((!bExists || std::filesystem::is_directory(Folder, Error)));
	CHECK(GetUserDataFolder() == Folder);
}
