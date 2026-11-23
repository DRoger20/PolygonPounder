#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "Core/Assert.h"

#include <stdexcept>

namespace
{
// Turns failed checks into exceptions so tests can assert on them instead of aborting the process.
void ThrowingAssertHandler(const char* Expression, const char*, int32, const char*)
{
	throw std::runtime_error(Expression);
}
} // namespace

#if defined(PP_SANITIZERS_ENABLED)
// The .NET runtime is never unloaded, so its own allocations are still live at exit. Suppressing them by module
// keeps LeakSanitizer useful here: engine code is also covered without the runtime by the main test executable.
extern "C" const char* __lsan_default_suppressions()
{
	return "leak:libcoreclr.so\nleak:libclrjit.so\nleak:libhostfxr.so\nleak:libhostpolicy.so\n"
		   "leak:libSystem.Native.so\nleak:System.Private.CoreLib.dll\n";
}
#endif

int main(int Argc, char** Argv)
{
	SetAssertHandler(&ThrowingAssertHandler);

	doctest::Context Context(Argc, Argv);
	return Context.run();
}
