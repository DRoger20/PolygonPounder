#include "Platform/UserFolders.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shlobj_core.h>
#else
#include <cstdlib>
#endif

#if !defined(_WIN32)
namespace
{
/** A folder an environment variable names. Relative ones do not count, as the XDG specification says. */
std::filesystem::path GetFolderFromEnvironment(const char* Variable)
{
	const char* Value = std::getenv(Variable);
	const std::filesystem::path Folder = Value != nullptr ? std::filesystem::path(Value) : std::filesystem::path();
	return Folder.is_absolute() ? Folder : std::filesystem::path();
}
} // namespace
#endif

std::filesystem::path GetUserDataFolder()
{
#if defined(_WIN32)
	wchar_t* Text = nullptr;
	const HRESULT Result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &Text);
	const std::filesystem::path Folder = SUCCEEDED(Result) ? std::filesystem::path(Text) : std::filesystem::path();
	// Also when it fails, as its documentation says.
	CoTaskMemFree(Text);
	return Folder;
#else
	const std::filesystem::path Home = GetFolderFromEnvironment("HOME");
#if defined(__APPLE__)
	return Home.empty() ? Home : Home / "Library" / "Application Support";
#else
	if (std::filesystem::path Data = GetFolderFromEnvironment("XDG_DATA_HOME"); !Data.empty())
	{
		return Data;
	}
	return Home.empty() ? Home : Home / ".local" / "share";
#endif
#endif
}
