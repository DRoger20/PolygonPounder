// LeakSanitizer settings for the engine's programs (tests, the Player, the Editor) in sanitizer builds, added to each
// by PP_AddSanitizerDefaults. They hide only leaks of third party modules that stay loaded until the process ends, so
// real leaks in engine code are still reported.

#if defined(PP_SANITIZERS_ENABLED)
// The engine compiles with hidden symbols, but these two must be in the program's dynamic symbol table: libraries'
// calls to dlclose only reach the one below through it, and so does GCC's sanitizer runtime, a shared library, when
// it looks for the suppressions.
#define PP_SANITIZER_EXPORT __attribute__((visibility("default")))

// The Vulkan loader unloads the (Mesa) driver when the instance is destroyed, which leaves LeakSanitizer unable to
// attribute the driver's own small allocations to a module. Keeping libraries mapped lets the suppressions below
// match them by name.
extern "C" PP_SANITIZER_EXPORT int dlclose(void*)
{
	return 0;
}

// The Vulkan driver, loader and validation layer; and the .NET runtime, which is never unloaded, so its own
// allocations are still live at exit.
extern "C" PP_SANITIZER_EXPORT const char* __lsan_default_suppressions()
{
	return "leak:libvulkan_lvp.so\nleak:libLLVM\nleak:libvulkan.so\nleak:libVkLayer_khronos_validation.so\n"
		   "leak:libcoreclr.so\nleak:libclrjit.so\nleak:libhostfxr.so\nleak:libhostpolicy.so\n"
		   "leak:libSystem.Native.so\nleak:System.Private.CoreLib.dll\n";
}
#endif
