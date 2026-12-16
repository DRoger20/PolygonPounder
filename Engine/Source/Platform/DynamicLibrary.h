#pragma once

#include <filesystem>
#include <memory>
#include <string>

/** A shared library (.dll, .so, .dylib) loaded at runtime. Unloaded when destroyed. */
class FDynamicLibrary
{
public:
	/** Loads the library at Path. Returns nullptr and sets OutError (if given) on failure. */
	static std::unique_ptr<FDynamicLibrary> Load(const std::filesystem::path& Path, std::string* OutError = nullptr);

	/** What the names of libraries end in on this system: ".dll", ".so" or ".dylib". */
	static const char* GetFileExtension();

	/**
	 * The library at Path is loaded in the process. A library stays loaded after its last FDynamicLibrary goes when the
	 * system will not unload it, such as on macOS when another image uses its weak symbols.
	 */
	static bool IsLoaded(const std::filesystem::path& Path);

	~FDynamicLibrary();

	FDynamicLibrary(const FDynamicLibrary&) = delete;
	FDynamicLibrary& operator=(const FDynamicLibrary&) = delete;

	/** Address of an exported symbol, or nullptr if the library has none with that name. */
	void* FindSymbol(const char* Name) const;

	/** Typed FindSymbol for functions: Library.FindFunction<int (*)(int)>("Name"). */
	template <typename TFunction>
	TFunction FindFunction(const char* Name) const
	{
		return reinterpret_cast<TFunction>(FindSymbol(Name));
	}

private:
	explicit FDynamicLibrary(void* InHandle) : Handle(InHandle) {}

	void* Handle = nullptr;
};
