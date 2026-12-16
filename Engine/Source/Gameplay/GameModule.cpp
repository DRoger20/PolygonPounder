#include "Gameplay/GameModule.h"

#include "Core/PathUtf8.h"
#include "Gameplay/EngineBuildId.h"
#include "Platform/DynamicLibrary.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <system_error>

namespace
{
/** Where the copies of loaded modules are. */
std::filesystem::path GetCopyFolder(std::error_code& OutError)
{
	return std::filesystem::temp_directory_path(OutError) / "PolygonPounder" / "Modules";
}

/** Removes the copies that programs which did not end properly left. */
void RemoveOldCopies(const std::filesystem::path& Folder)
{
	constexpr std::chrono::hours MaxAge(24);
	const auto Now = std::filesystem::file_time_type::clock::now();
	std::error_code Error;
	std::vector<std::filesystem::path> Old;
	for (auto It = std::filesystem::directory_iterator(Folder, Error);
		 !Error && It != std::filesystem::directory_iterator();
		 It.increment(Error))
	{
		std::error_code TimeError;
		if (const auto Time = It->last_write_time(TimeError); !TimeError && Now - Time > MaxAge)
		{
			Old.push_back(It->path());
		}
	}
	for (const std::filesystem::path& File : Old)
	{
		// One that is still loaded somewhere stays.
		std::filesystem::remove(File, Error);
	}
}

/** Copies a module under a name no other copy has. */
std::filesystem::path CopyModule(const std::filesystem::path& File, std::error_code& OutError)
{
	const std::filesystem::path Folder = GetCopyFolder(OutError);
	if (OutError)
	{
		return {};
	}
	std::filesystem::create_directories(Folder, OutError);
	RemoveOldCopies(Folder);

	std::random_device Random;
	char Suffix[32];
	std::snprintf(Suffix, sizeof(Suffix), "-%08x%08x", Random(), Random());
	std::filesystem::path Copy = Folder / File.stem();
	Copy += Suffix;
	Copy += File.extension();
	std::filesystem::copy_file(File, Copy, OutError);
	if (!OutError)
	{
		// The copy's age counts from now, not from when the module was built.
		std::error_code TimeError;
		std::filesystem::last_write_time(Copy, std::filesystem::file_time_type::clock::now(), TimeError);
	}
	return Copy;
}

void LogForModule(ELogVerbosity Verbosity, const char* Category, const std::string& Message)
{
	FLog::Logf(Verbosity, Category, "%s", Message.c_str());
}
} // namespace

std::unique_ptr<FGameModule> FGameModule::Load(const std::filesystem::path& File, bool bCopy, std::string& OutError)
{
	std::unique_ptr<FGameModule> Module(new FGameModule());
	std::error_code Error;
	if (!std::filesystem::is_regular_file(File, Error))
	{
		OutError = "the file does not exist";
		return nullptr;
	}
	if (bCopy)
	{
		Module->Copy = CopyModule(File, Error);
		if (Error)
		{
			OutError = "it cannot be copied to " + PathToUtf8(Module->Copy) + ": " + Error.message();
			return nullptr;
		}
	}
	// An absolute path, or the system would look for the library in its own folders too.
	const std::filesystem::path Absolute = std::filesystem::absolute(bCopy ? Module->Copy : File, Error);
	Module->Library = FDynamicLibrary::Load(Absolute, &OutError);
	if (!Module->Library)
	{
		return nullptr;
	}
	const auto GetBuildId = Module->Library->FindFunction<FGameModuleBuildIdFunction>(GameModuleBuildIdName);
	Module->StartFunction = Module->Library->FindFunction<FGameModuleStartFunction>(GameModuleStartName);
	if (GetBuildId == nullptr || Module->StartFunction == nullptr)
	{
		OutError = "it is not a game module";
		return nullptr;
	}
	if (std::strcmp(GetBuildId(), GetEngineBuildId()) != 0)
	{
		OutError = "it was compiled with another build of the engine, so it has to be compiled again";
		return nullptr;
	}
	return Module;
}

FGameModule::~FGameModule()
{
	if (Info.Image != nullptr)
	{
		FTypeIds::GetTable().ForgetImage(Info.Image);
	}
	Library.reset();
	if (!Copy.empty())
	{
		std::error_code Error;
		std::filesystem::remove(Copy, Error);
	}
}

void FGameModule::Start()
{
	FGameModuleHost Host;
	Host.TypeIds = &FTypeIds::GetTable();
	Host.Log = &LogForModule;
	Host.CheckFailed = &CallAssertHandler;
	StartFunction(Host, Info);
}

std::filesystem::path GetGameModulePath(const std::string& Name)
{
	return Name.empty() ? std::filesystem::path()
						: std::filesystem::path("Binaries") / PathFromUtf8(Name + FDynamicLibrary::GetFileExtension());
}
