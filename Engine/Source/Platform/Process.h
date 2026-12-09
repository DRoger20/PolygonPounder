#pragma once

#include "Core/CoreTypes.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct FProcessDesc
{
	/** The program: a path, or a bare name looked up on the PATH (such as "dotnet"). UTF-8. */
	std::string Program;
	/** Passed to the program as they are, one argument each (no shell, so no quoting is needed). UTF-8. */
	std::vector<std::string> Arguments;
	/** Where it runs; empty for the caller's working directory. */
	std::filesystem::path WorkingDirectory;
};

/**
 * A child process whose standard output and standard error are collected, merged in the order they were written, for
 * the caller to read without waiting: for example a build the editor runs while staying responsive. Its standard
 * input is empty. Destroying an FProcess that still runs kills it.
 */
class FProcess
{
public:
	/** Starts the program; nullptr, with the reason in OutError, if it cannot be started (for example not found). */
	static std::unique_ptr<FProcess> Start(const FProcessDesc& Desc, std::string* OutError = nullptr);

	~FProcess();

	FProcess(const FProcess&) = delete;
	FProcess& operator=(const FProcess&) = delete;

	/** What the process wrote since the last call. Never waits. */
	std::string ReadOutput();

	/** True while the process runs. Never waits. */
	bool IsRunning();

	/** The exit code once the process has finished (a killed process has a non-zero one), nullopt while it runs. */
	std::optional<int32> GetExitCode();

	/** Waits for the process to finish and returns its exit code. What it wrote stays for ReadOutput. */
	int32 Wait();

	/** Ends the process at once. */
	void Kill();

private:
	FProcess();

	/** Moves what the pipe holds into Output. */
	void DrainPipe();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
	std::string Output;
};
