#pragma once

#include "Gameplay/GameModuleApi.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class FDynamicLibrary;
class UClass;

/**
 * A game's C++ code, compiled into a library of its own that a running program can load, and replace by a newer build.
 *
 * The module has its own copy of the engine code it uses, linked from the engine's static libraries, so it needs no
 * other file and the program exports nothing. The few things a process has one of (type ids, the log, the handler of
 * failed checks) it gets from the program. Memory may be freed by the other side, since both use the same C++ runtime.
 * Objects whose classes or templates the module defines run its code: none may be left when it is unloaded.
 */
class FGameModule
{
public:
	/**
	 * Loads a module's file, without running any of its code yet (see Start). Null, with the reason, if it cannot be
	 * loaded, is no game module, or was built with another build of the engine. With bCopy, a copy is loaded from the
	 * system's folder for temporary files, so that the file itself can be written by the next build.
	 */
	static std::unique_ptr<FGameModule> Load(const std::filesystem::path& File, bool bCopy, std::string& OutError);

	/** Unloads it. */
	~FGameModule();

	FGameModule(const FGameModule&) = delete;
	FGameModule& operator=(const FGameModule&) = delete;

	/** Connects the module to this program. Once, before using its classes, and after unloading an older build of it.
	 */
	void Start();

	/** The classes it defines, once it is started. */
	const std::vector<const UClass*>& GetClasses() const { return Info.Classes; }

private:
	FGameModule() = default;

	std::unique_ptr<FDynamicLibrary> Library;
	FGameModuleStartFunction StartFunction = nullptr;
	FGameModuleInfo Info;
	/** The copy that was loaded, or empty. */
	std::filesystem::path Copy;
};

/**
 * Where the module of a project's C++ code (FProject::GameModule) is once it is compiled, relative to the project:
 * "Binaries/Game.dll", "Binaries/Game.so" or "Binaries/Game.dylib". Empty for no name.
 */
std::filesystem::path GetGameModulePath(const std::string& Name);
