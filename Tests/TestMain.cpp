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

int main(int Argc, char** Argv)
{
	SetAssertHandler(&ThrowingAssertHandler);

	doctest::Context Context(Argc, Argv);
	return Context.run();
}
