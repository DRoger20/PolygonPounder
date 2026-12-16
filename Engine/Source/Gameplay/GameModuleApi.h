#pragma once

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/TypeIds.h"

#include <string>
#include <vector>

class UClass;

// What a program and the game module it loads say to each other: two C functions that the module exports. The code the
// header tool writes for a module defines them, with PP_IMPLEMENT_GAME_MODULE.

/** The things a process has one of, which the program gives its module. */
struct FGameModuleHost
{
	ITypeIdTable* TypeIds = nullptr;
	void (*Log)(ELogVerbosity Verbosity, const char* Category, const std::string& Message) = nullptr;
	/** Called when a check fails, after logging; the module ends the process if it returns. */
	FAssertHandler CheckFailed = nullptr;
};

/** What the module answers with. */
struct FGameModuleInfo
{
	/** Identifies the module's image (FTypeIds::GetImage). */
	const void* Image = nullptr;
	std::vector<const UClass*> Classes;
};

using FGetClassesFunction = void (*)(std::vector<const UClass*>& OutClasses);

/** The module's side: connects this image to the program and lists its classes. */
void StartGameModule(const FGameModuleHost& Host, FGetClassesFunction GetClasses, FGameModuleInfo& OutInfo);

#if defined(_WIN32)
#define PP_MODULE_EXPORT extern "C" __declspec(dllexport)
#else
#define PP_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

/** The id of the engine the module was built with, for the program to compare before it calls anything else. */
using FGameModuleBuildIdFunction = const char* (*)();
inline constexpr const char* GameModuleBuildIdName = "PolygonPounderModuleBuildId";

using FGameModuleStartFunction = void (*)(const FGameModuleHost& Host, FGameModuleInfo& OutInfo);
inline constexpr const char* GameModuleStartName = "PolygonPounderModuleStart";

#define PP_IMPLEMENT_GAME_MODULE(GetClasses)                                                                           \
	PP_MODULE_EXPORT const char* PolygonPounderModuleBuildId()                                                         \
	{                                                                                                                  \
		return GetEngineBuildId();                                                                                     \
	}                                                                                                                  \
	PP_MODULE_EXPORT void PolygonPounderModuleStart(const FGameModuleHost& Host, FGameModuleInfo& OutInfo)             \
	{                                                                                                                  \
		StartGameModule(Host, &GetClasses, OutInfo);                                                                   \
	}
