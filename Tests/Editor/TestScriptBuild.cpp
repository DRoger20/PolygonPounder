#include "Core/Log.h"
#include "Editor/ScriptBuild.h"

#include "../TestChildProcess.h"

#include <doctest/doctest.h>

#include <chrono>
#include <thread>

namespace
{
struct FLoggedLine
{
	ELogVerbosity Verbosity;
	std::string Category;
	std::string Message;
};

/** Collects what is logged while it lives. */
struct FLogCapture
{
	FLogCapture()
	{
		FLog::SetSink([this](ELogVerbosity Verbosity, const char* Category, const std::string& Message)
					  { Lines.push_back({Verbosity, Category, Message}); });
	}
	~FLogCapture() { FLog::SetSink(nullptr); }
	FLogCapture(const FLogCapture&) = delete;
	FLogCapture& operator=(const FLogCapture&) = delete;

	std::vector<FLoggedLine> Lines;
};

/** Polls the build until it finishes (or a generous deadline passes) and returns its exit code. */
std::optional<int32> Finish(FScriptBuild& Build)
{
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	for (;;)
	{
		if (const std::optional<int32> ExitCode = Build.Poll())
		{
			return ExitCode;
		}
		if (std::chrono::steady_clock::now() > Deadline)
		{
			return std::nullopt;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
}
} // namespace

TEST_CASE("Build output lines are classified as MSBuild and the C# compiler write them")
{
	CHECK(ClassifyBuildLine("Program.cs(3,5): error CS1002: ; expected [Game.csproj]") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("C:\\Game\\Player.cs(10,1): warning CS0168: The variable 'x' is declared but never used") ==
		  ELogVerbosity::Warning);
	CHECK(ClassifyBuildLine("MSBUILD : error MSB1009: Project file does not exist.") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("  error NETSDK1045: The current .NET SDK does not support targeting .NET 11.0.") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("warning NU1603: something about packages") == ELogVerbosity::Warning);
	CHECK(ClassifyBuildLine("  Game -> E:\\Game\\bin\\Game.dll") == ELogVerbosity::Log);
	CHECK(ClassifyBuildLine("Determining projects to restore... no errors") == ELogVerbosity::Log);
	CHECK(ClassifyBuildLine("") == ELogVerbosity::Log);
}

TEST_CASE("A script build logs its output line by line at the verbosity of each line, and reports its exit code")
{
	FLogCapture Log;
	std::unique_ptr<FScriptBuild> Build = FScriptBuild::Start(MakeTestChild(
		1, {"Restoring", "", "Player.cs(3,5): error CS1002: ; expected", "Enemy.cs(1,1): warning CS0168: unused"}));
	REQUIRE(Build != nullptr);
	CHECK(Finish(*Build) == 1);
	std::vector<FLoggedLine> BuildLines;
	for (const FLoggedLine& Line : Log.Lines)
	{
		if (Line.Category == "Build")
		{
			BuildLines.push_back(Line);
		}
	}
	// Blank lines are skipped; "done" is the child's last line, from standard error.
	REQUIRE(BuildLines.size() == 4);
	CHECK(BuildLines[0].Message == "Restoring");
	CHECK(BuildLines[0].Verbosity == ELogVerbosity::Log);
	CHECK(BuildLines[1].Message == "Player.cs(3,5): error CS1002: ; expected");
	CHECK(BuildLines[1].Verbosity == ELogVerbosity::Error);
	CHECK(BuildLines[2].Verbosity == ELogVerbosity::Warning);
	CHECK(BuildLines[3].Message == "done");
	// Finished builds stay finished.
	CHECK(Build->Poll() == 1);
}

TEST_CASE("A script build that cannot start says why, and a cancelled one ends with a failure")
{
	FLogCapture Log;
	FProcessDesc Missing;
	Missing.Program = "pp_there_is_no_such_build_tool";
	CHECK(FScriptBuild::Start(Missing) == nullptr);
	REQUIRE(Log.Lines.size() == 1);
	CHECK(Log.Lines[0].Verbosity == ELogVerbosity::Error);
	CHECK(Log.Lines[0].Message.find("pp_there_is_no_such_build_tool") != std::string::npos);

	std::unique_ptr<FScriptBuild> Build = FScriptBuild::Start(MakeTestChild(0, {"sleep"}));
	REQUIRE(Build != nullptr);
	CHECK_FALSE(Build->Poll().has_value());
	Build->Cancel();
	const std::optional<int32> ExitCode = Finish(*Build);
	REQUIRE(ExitCode.has_value());
	CHECK(*ExitCode != 0);
}
