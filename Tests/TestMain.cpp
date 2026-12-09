#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "Core/Assert.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <thread>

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

namespace
{
/**
 * The test program doubles as the child process the process tests start: "--pp-child EXIT_CODE [WORDS...]" writes each
 * word on a line of its own to standard output, then "done" to standard error, and exits with EXIT_CODE. The word
 * "sleep" waits 30 seconds instead (for tests that kill the child), and "cwd" writes the working directory.
 */
int RunAsChild(int Argc, char** Argv)
{
	for (int Index = 3; Index < Argc; ++Index)
	{
		if (std::strcmp(Argv[Index], "sleep") == 0)
		{
			std::this_thread::sleep_for(std::chrono::seconds(30));
			continue;
		}
		if (std::strcmp(Argv[Index], "cwd") == 0)
		{
			const std::u8string Directory = std::filesystem::current_path().u8string();
			std::printf("%s\n", std::string(Directory.begin(), Directory.end()).c_str());
			std::fflush(stdout);
			continue;
		}
		std::fputs(Argv[Index], stdout);
		std::fputs("\n", stdout);
		std::fflush(stdout);
	}
	std::fputs("done\n", stderr);
	return std::atoi(Argv[2]);
}
} // namespace

int main(int Argc, char** Argv)
{
	if (Argc >= 3 && std::strcmp(Argv[1], "--pp-child") == 0)
	{
		return RunAsChild(Argc, Argv);
	}
	SetAssertHandler(&ThrowingAssertHandler);

	doctest::Context Context(Argc, Argv);
	return Context.run();
}
