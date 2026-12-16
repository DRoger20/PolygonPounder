#include <doctest/doctest.h>

#include "Platform/DynamicLibrary.h"

#include <string>

namespace
{
// A library every supported platform has, and a function it exports.
#if defined(_WIN32)
constexpr const char* SystemLibrary = "kernel32.dll";
constexpr const char* SystemFunction = "GetTickCount";
#elif defined(__APPLE__)
constexpr const char* SystemLibrary = "/usr/lib/libSystem.B.dylib";
constexpr const char* SystemFunction = "strlen";
#else
constexpr const char* SystemLibrary = "libc.so.6";
constexpr const char* SystemFunction = "strlen";
#endif
} // namespace

TEST_CASE("Dynamic libraries load and expose their symbols")
{
	std::string Error;
	std::unique_ptr<FDynamicLibrary> Library = FDynamicLibrary::Load(SystemLibrary, &Error);
	REQUIRE_MESSAGE(Library != nullptr, Error);
	CHECK(Library->FindSymbol(SystemFunction) != nullptr);
	CHECK(Library->FindFunction<void (*)()>(SystemFunction) != nullptr);
	CHECK(Library->FindSymbol("PolygonPounderNoSuchSymbol") == nullptr);
}

TEST_CASE("Loading a missing dynamic library fails with a reason")
{
	std::string Error;
	CHECK(FDynamicLibrary::Load("pp_definitely_missing_library_42", &Error) == nullptr);
	CHECK_FALSE(Error.empty());
	CHECK(FDynamicLibrary::Load("pp_definitely_missing_library_42") == nullptr);
	CHECK_FALSE(FDynamicLibrary::IsLoaded("pp_definitely_missing_library_42"));
}

TEST_CASE("A library the program uses is loaded")
{
	CHECK(FDynamicLibrary::IsLoaded(SystemLibrary));
}
