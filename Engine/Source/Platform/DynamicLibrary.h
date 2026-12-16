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
