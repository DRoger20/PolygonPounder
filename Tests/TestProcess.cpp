#include <doctest/doctest.h>

#include "TestChildProcess.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>

namespace
{
/** The output as lines, without the carriage returns Windows adds. */
std::vector<std::string> Lines(const std::string& Output)
{
	std::vector<std::string> Result;
	std::string Line;
	for (const char Character : Output)
	{
		if (Character == '\n')
		{
			Result.push_back(Line);
			Line.clear();
		}
		else if (Character != '\r')
		{
			Line += Character;
		}
	}
	return Result;
}
} // namespace

TEST_CASE("A child process gets its arguments as they are, and its output and exit code are collected")
{
	std::string Error;
	const std::unique_ptr<FProcess> Process =
		FProcess::Start(MakeTestChild(3, {"hello", "two words", "quote\"d", "back\\slash\\", ""}), &Error);
	REQUIRE_MESSAGE(Process != nullptr, Error);
	CHECK(Process->Wait() == 3);
	CHECK_FALSE(Process->IsRunning());
	CHECK(Process->GetExitCode() == 3);
	// Standard output and standard error both arrive, in the order they were written.
	CHECK(Lines(Process->ReadOutput()) ==
		  std::vector<std::string>{"hello", "two words", "quote\"d", "back\\slash\\", "", "done"});
	CHECK(Process->ReadOutput().empty());
}

TEST_CASE("A running process's output can be read as it comes, and the process killed")
{
	const std::unique_ptr<FProcess> Process = FProcess::Start(MakeTestChild(0, {"first", "sleep", "never"}));
	REQUIRE(Process != nullptr);
	std::string Output;
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (Output.find("first") == std::string::npos && std::chrono::steady_clock::now() < Deadline)
	{
		Output += Process->ReadOutput();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	CHECK(Lines(Output) == std::vector<std::string>{"first"});
	CHECK(Process->IsRunning());
	CHECK_FALSE(Process->GetExitCode().has_value());

	Process->Kill();
	CHECK(Process->Wait() != 0);
	CHECK_FALSE(Process->IsRunning());
	CHECK(Process->ReadOutput().find("never") == std::string::npos);
}

TEST_CASE("A process runs in the working directory it is given")
{
	const std::filesystem::path Directory = std::filesystem::temp_directory_path();
	FProcessDesc Desc = MakeTestChild(0, {"cwd"});
	Desc.WorkingDirectory = Directory;
	const std::unique_ptr<FProcess> Process = FProcess::Start(Desc);
	REQUIRE(Process != nullptr);
	CHECK(Process->Wait() == 0);
	const std::vector<std::string> Output = Lines(Process->ReadOutput());
	REQUIRE(Output.size() == 2);
	const std::filesystem::path Reported(std::u8string(Output[0].begin(), Output[0].end()));
	CHECK(std::filesystem::equivalent(Reported, Directory));
}

TEST_CASE("A child process does not hold on to files that were open when it was started")
{
	const std::filesystem::path File = std::filesystem::temp_directory_path() / "pp_process_open_file.txt";
	std::ofstream Stream(File);
	const std::unique_ptr<FProcess> Process = FProcess::Start(MakeTestChild(0, {"sleep"}));
	REQUIRE(Process != nullptr);
	Stream << "Written while the child runs";
	Stream.close();
	// On Windows, a file that somebody has open cannot be deleted.
	std::error_code Error;
	CHECK(std::filesystem::remove(File, Error));
	CHECK_MESSAGE(!Error, Error.message());
	CHECK(Process->IsRunning());
}

TEST_CASE("A program that cannot be started fails with the reason, and a running one is killed when let go")
{
	FProcessDesc Missing;
	Missing.Program = "pp_there_is_no_such_program";
	std::string Error;
	CHECK(FProcess::Start(Missing, &Error) == nullptr);
	CHECK(Error.find("pp_there_is_no_such_program") != std::string::npos);

	// Letting go of a process that sleeps for 30 seconds does not wait for it.
	const auto Before = std::chrono::steady_clock::now();
	{
		const std::unique_ptr<FProcess> Process = FProcess::Start(MakeTestChild(0, {"sleep"}));
		REQUIRE(Process != nullptr);
	}
	CHECK(std::chrono::steady_clock::now() - Before < std::chrono::seconds(20));
}
