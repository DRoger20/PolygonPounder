#include <doctest/doctest.h>

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/Timer.h"

#include <string>
#include <vector>

TEST_CASE("Log routes messages to the sink with formatting")
{
	std::vector<std::string> Messages;
	FLog::SetSink([&](ELogVerbosity, const char* Category, const std::string& Message)
				  { Messages.push_back(std::string(Category) + ":" + Message); });

	PP_LOG(Test, Log, "Hello %s %d", "world", 42);
	FLog::SetSink(nullptr);

	REQUIRE(Messages.size() == 1);
	CHECK(Messages[0] == "Test:Hello world 42");
}

TEST_CASE("Log honours the minimum verbosity")
{
	int32 Count = 0;
	FLog::SetSink([&](ELogVerbosity, const char*, const std::string&) { ++Count; });

	FLog::SetMinVerbosity(ELogVerbosity::Warning);
	PP_LOG(Test, Verbose, "dropped");
	PP_LOG(Test, Log, "dropped");
	PP_LOG(Test, Warning, "kept");
	PP_LOG(Test, Error, "kept");
	FLog::SetMinVerbosity(ELogVerbosity::Log);
	FLog::SetSink(nullptr);

	CHECK(Count == 2);
}

TEST_CASE("Failed checks reach the assert handler")
{
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK_THROWS([] { PP_CHECK(1 == 2); }());
	CHECK_THROWS([] { PP_CHECKF(false, "boom"); }());
	CHECK_NOTHROW([] { PP_CHECK(1 == 1); }());
	FLog::SetSink(nullptr);
}

TEST_CASE("Fixed timestep clock produces whole steps")
{
	FFixedTimestepClock Clock(0.01, 8);

	CHECK(Clock.Advance(0.005) == 0);
	CHECK(Clock.Advance(0.005) == 1);
	CHECK(Clock.Advance(0.035) == 3);
	CHECK(Clock.Advance(-1.0) == 0); // Negative deltas are ignored.
}

TEST_CASE("Fixed timestep clock clamps hitches")
{
	FFixedTimestepClock Clock(0.01, 4);
	CHECK(Clock.Advance(10.0) == 4);
	CHECK(Clock.Advance(0.0) == 0); // Backlog was dropped rather than carried over.
	CHECK(Clock.GetAlpha() == doctest::Approx(0.0));
}

TEST_CASE("Fixed timestep clock reports interpolation alpha")
{
	FFixedTimestepClock Clock(0.01, 8);
	Clock.Advance(0.015);
	CHECK(Clock.GetAlpha() == doctest::Approx(0.5).epsilon(0.001));
	Clock.Reset();
	CHECK(Clock.GetAlpha() == doctest::Approx(0.0));
}

TEST_CASE("Invalid clock parameters are rejected")
{
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK_THROWS(FFixedTimestepClock(0.0, 4));
	CHECK_THROWS(FFixedTimestepClock(0.01, 0));
	FLog::SetSink(nullptr);
}
