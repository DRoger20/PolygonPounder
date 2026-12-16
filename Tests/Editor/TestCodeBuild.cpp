#include "Core/Log.h"
#include "Editor/CodeBuild.h"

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
std::optional<int32> Finish(FCodeBuild& Build)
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

TEST_CASE("Build output lines are classified as compilers, MSBuild and CMake write them")
{
	CHECK(ClassifyBuildLine("Program.cs(3,5): error CS1002: ; expected [Game.csproj]") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("C:\\Game\\Player.cs(10,1): warning CS0168: The variable 'x' is declared but never used") ==
		  ELogVerbosity::Warning);
	CHECK(ClassifyBuildLine("MSBUILD : error MSB1009: Project file does not exist.") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("  error NETSDK1045: The current .NET SDK does not support targeting .NET 11.0.") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("warning NU1603: something about packages") == ELogVerbosity::Warning);
	// MSVC and its linker, GCC and Clang, and the header tool.
	CHECK(
		ClassifyBuildLine("E:\\Game\\Source\\Door.cpp(5,2): error C2065: 'x': undeclared identifier [E:\\G.vcxproj]") ==
		ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("Door.cpp(1,10): fatal error C1083: Cannot open include file: 'X.h'") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("Door.obj : error LNK2019: unresolved external symbol") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("/home/me/Game/Source/Door.cpp:5:2: error: 'x' was not declared in this scope") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("Source/Door.cpp:1:10: fatal error: X.h: No such file or directory") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("Source/Door.cpp:7:6: warning: unused variable 'y' [-Wunused-variable]") ==
		  ELogVerbosity::Warning);
	CHECK(ClassifyBuildLine("E:/Game/Source/Door.h(9): error: UPROPERTY marks a static member") ==
		  ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("CMake Error at CMakeLists.txt:8 (message):") == ELogVerbosity::Error);
	CHECK(ClassifyBuildLine("CMake Warning (dev) at CMakeLists.txt:1 (project):") == ELogVerbosity::Warning);
	CHECK(ClassifyBuildLine("  ErrorScreen.cpp") == ELogVerbosity::Log);
	CHECK(ClassifyBuildLine("  Game -> E:\\Game\\bin\\Game.dll") == ELogVerbosity::Log);
	CHECK(ClassifyBuildLine("Determining projects to restore... no errors") == ELogVerbosity::Log);
	CHECK(ClassifyBuildLine("") == ELogVerbosity::Log);
}

TEST_CASE("A build logs its output line by line at the verbosity of each line, and reports its exit code")
{
	FLogCapture Log;
	std::unique_ptr<FCodeBuild> Build = FCodeBuild::Start({MakeTestChild(
		1, {"Restoring", "", "Player.cs(3,5): error CS1002: ; expected", "Enemy.cs(1,1): warning CS0168: unused"})});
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

TEST_CASE("The commands of a build run one after the other until one fails")
{
	FLogCapture Log;
	const auto Messages = [&Log]()
	{
		std::vector<std::string> Lines;
		for (const FLoggedLine& Line : Log.Lines)
		{
			if (Line.Message != "done")
			{
				Lines.push_back(Line.Message);
			}
		}
		Log.Lines.clear();
		return Lines;
	};
	std::unique_ptr<FCodeBuild> Build = FCodeBuild::Start(
		{MakeTestChild(0, {"prepare"}), MakeTestChild(0, {"compile"}), MakeTestChild(0, {"scripts"})});
	REQUIRE(Build != nullptr);
	CHECK(Finish(*Build) == 0);
	CHECK(Messages() == std::vector<std::string>{"prepare", "compile", "scripts"});

	Build =
		FCodeBuild::Start({MakeTestChild(0, {"prepare"}), MakeTestChild(3, {"compile"}), MakeTestChild(0, {"never"})});
	REQUIRE(Build != nullptr);
	CHECK(Finish(*Build) == 3);
	CHECK(Messages() == std::vector<std::string>{"prepare", "compile"});

	FProcessDesc Missing;
	Missing.Program = "pp_there_is_no_such_build_tool";
	Build = FCodeBuild::Start({MakeTestChild(0, {"prepare"}), Missing});
	REQUIRE(Build != nullptr);
	const std::optional<int32> ExitCode = Finish(*Build);
	REQUIRE(ExitCode.has_value());
	CHECK(*ExitCode != 0);
	const std::vector<std::string> Lines = Messages();
	REQUIRE(Lines.size() == 2);
	CHECK(Lines[1].find("pp_there_is_no_such_build_tool") != std::string::npos);

	CHECK(FCodeBuild::Start({}) == nullptr);
}

TEST_CASE("A build that cannot start says why, and a cancelled one ends with a failure")
{
	FLogCapture Log;
	FProcessDesc Missing;
	Missing.Program = "pp_there_is_no_such_build_tool";
	CHECK(FCodeBuild::Start({Missing}) == nullptr);
	REQUIRE(Log.Lines.size() == 1);
	CHECK(Log.Lines[0].Verbosity == ELogVerbosity::Error);
	CHECK(Log.Lines[0].Message.find("pp_there_is_no_such_build_tool") != std::string::npos);

	std::unique_ptr<FCodeBuild> Build = FCodeBuild::Start({MakeTestChild(0, {"sleep"}), MakeTestChild(0, {"never"})});
	REQUIRE(Build != nullptr);
	CHECK_FALSE(Build->Poll().has_value());
	Build->Cancel();
	const std::optional<int32> ExitCode = Finish(*Build);
	REQUIRE(ExitCode.has_value());
	CHECK(*ExitCode != 0);
}
