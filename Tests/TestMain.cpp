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
// The Vulkan loader unloads the (Mesa) driver when the instance is destroyed, which leaves LeakSanitizer unable to
// attribute the driver's own small allocations to a module. Keeping libraries mapped lets the suppressions below
// match them by name, so real leaks in engine code are still reported.
extern "C" int dlclose(void*)
{
	return 0;
}

extern "C" const char* __lsan_default_suppressions()
{
	return "leak:libvulkan_lvp.so\nleak:libLLVM\nleak:libvulkan.so\nleak:libVkLayer_khronos_validation.so\n";
}
#endif

int main(int Argc, char** Argv)
{
	SetAssertHandler(&ThrowingAssertHandler);

	doctest::Context Context(Argc, Argv);
	return Context.run();
}
