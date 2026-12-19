// LeakSanitizer settings for the engine's programs (tests, the Player, the Editor) in sanitizer builds, added to each
// by PP_AddSanitizerDefaults. They hide only leaks of third party modules that stay loaded until the process ends, so
// real leaks in engine code are still reported.

#if defined(PP_SANITIZERS_ENABLED)

#if defined(__linux__)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <link.h>

#include <cstring>
#endif

// The engine compiles with hidden symbols, but these must be in the program's dynamic symbol table: libraries' calls
// to dlclose only reach the one below through it, and so does GCC's sanitizer runtime, a shared library, when it looks
// for the suppressions.
#define PP_SANITIZER_EXPORT __attribute__((visibility("default")))

#if defined(__linux__)
// The Vulkan loader unloads the (Mesa) driver and the layers when the instance is destroyed, which leaves
// LeakSanitizer unable to attribute their own small allocations to a module. Keeping those libraries mapped lets the
// suppressions below match them by name. Every other library is closed as usual: the program's own calls bind to this
// function too, and game modules must really unload. (On macOS libraries bind to the system's dlclose, so only the
// program's own calls would reach one defined here.)
extern "C" PP_SANITIZER_EXPORT int dlclose(void* Handle)
{
	link_map* Map = nullptr;
	if (dlinfo(Handle, RTLD_DI_LINKMAP, &Map) == 0 && Map != nullptr && Map->l_name != nullptr)
	{
		const char* Slash = std::strrchr(Map->l_name, '/');
		const char* Name = Slash != nullptr ? Slash + 1 : Map->l_name;
		if (std::strncmp(Name, "libvulkan_", 10) == 0 || std::strncmp(Name, "libVkLayer_", 11) == 0)
		{
			return 0;
		}
	}
	using FDlclose = int (*)(void*);
	static const FDlclose SystemDlclose = reinterpret_cast<FDlclose>(dlsym(RTLD_NEXT, "dlclose"));
	return SystemDlclose(Handle);
}
#endif

// The Vulkan driver, loader and validation layer; and the .NET runtime, which is never unloaded, so its own
// allocations are still live at exit.
extern "C" PP_SANITIZER_EXPORT const char* __lsan_default_suppressions()
{
	return "leak:libvulkan_lvp.so\nleak:libLLVM\nleak:libvulkan.so\nleak:libVkLayer_khronos_validation.so\n"
		   "leak:libcoreclr.so\nleak:libclrjit.so\nleak:libhostfxr.so\nleak:libhostpolicy.so\n"
		   "leak:libSystem.Native.so\nleak:System.Private.CoreLib.dll\n";
}
#endif
