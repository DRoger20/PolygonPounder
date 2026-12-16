#include "Platform/DynamicLibrary.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

std::unique_ptr<FDynamicLibrary> FDynamicLibrary::Load(const std::filesystem::path& Path, std::string* OutError)
{
#if defined(_WIN32)
	HMODULE Module = LoadLibraryW(Path.c_str());
	if (Module == nullptr)
	{
		if (OutError != nullptr)
		{
			*OutError = "LoadLibrary failed with error " + std::to_string(GetLastError());
		}
		return nullptr;
	}
	return std::unique_ptr<FDynamicLibrary>(new FDynamicLibrary(static_cast<void*>(Module)));
#else
	void* Module = dlopen(Path.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (Module == nullptr)
	{
		if (OutError != nullptr)
		{
			const char* Error = dlerror();
			*OutError = Error != nullptr ? Error : "dlopen failed";
		}
		return nullptr;
	}
	return std::unique_ptr<FDynamicLibrary>(new FDynamicLibrary(Module));
#endif
}

const char* FDynamicLibrary::GetFileExtension()
{
#if defined(_WIN32)
	return ".dll";
#elif defined(__APPLE__)
	return ".dylib";
#else
	return ".so";
#endif
}

bool FDynamicLibrary::IsLoaded(const std::filesystem::path& Path)
{
#if defined(_WIN32)
	return GetModuleHandleW(Path.c_str()) != nullptr;
#else
	// RTLD_NOLOAD finds a loaded library without loading it, and counts one more reference to it.
	void* Module = dlopen(Path.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
	if (Module == nullptr)
	{
		return false;
	}
	dlclose(Module);
	return true;
#endif
}

FDynamicLibrary::~FDynamicLibrary()
{
#if defined(_WIN32)
	FreeLibrary(static_cast<HMODULE>(Handle));
#else
	dlclose(Handle);
#endif
}

void* FDynamicLibrary::FindSymbol(const char* Name) const
{
#if defined(_WIN32)
	return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(Handle), Name));
#else
	return dlsym(Handle, Name);
#endif
}
