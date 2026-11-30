#include "Platform/ExecutablePath.h"

#include "Core/CoreTypes.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <string>
#include <system_error>

std::filesystem::path GetExecutablePath()
{
#if defined(_WIN32)
	// The path may be longer than MAX_PATH; GetModuleFileNameW fills the whole buffer when it is too small.
	std::wstring Buffer(MAX_PATH, L'\0');
	for (;;)
	{
		const DWORD Length = GetModuleFileNameW(nullptr, Buffer.data(), static_cast<DWORD>(Buffer.size()));
		if (Length == 0)
		{
			return std::filesystem::path();
		}
		if (Length < Buffer.size())
		{
			Buffer.resize(Length);
			return std::filesystem::path(Buffer);
		}
		Buffer.resize(Buffer.size() * 2);
	}
#elif defined(__APPLE__)
	uint32_t Size = 0;
	_NSGetExecutablePath(nullptr, &Size);
	std::string Buffer(Size, '\0');
	if (_NSGetExecutablePath(Buffer.data(), &Size) != 0)
	{
		return std::filesystem::path();
	}
	const size_t End = Buffer.find('\0');
	if (End != std::string::npos)
	{
		Buffer.resize(End);
	}
	// The path may go through symbolic links or "..".
	std::error_code Error;
	const std::filesystem::path Path = std::filesystem::weakly_canonical(Buffer, Error);
	return Error ? std::filesystem::path() : Path;
#else
	std::error_code Error;
	const std::filesystem::path Path = std::filesystem::read_symlink("/proc/self/exe", Error);
	return Error ? std::filesystem::path() : Path;
#endif
}
