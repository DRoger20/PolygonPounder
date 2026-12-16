#pragma once

#include "Core/CoreTypes.h"
#include "Core/Log.h"
#include "Platform/Process.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * How a line of build output is logged: Error for errors and Warning for warnings as compilers, MSBuild and CMake write
 * them ("File.cs(3,5): error CS1002: ...", "File.cpp:3:5: error: ...", "CMake Error at ..."), Log for the rest.
 */
ELogVerbosity ClassifyBuildLine(std::string_view Line);

/**
 * A build of the game's code running in the background: commands that run one after the other, such as CMake's two
 * steps and dotnet's one, each only if the ones before succeeded. Their output goes to the log line by line as it
 * arrives (category Build), each line at the verbosity ClassifyBuildLine gives it. Destroying a build that still runs
 * cancels it.
 */
class FCodeBuild
{
public:
	/** Starts the first command; nullptr (after logging why) if it cannot be started, or if there are none. */
	static std::unique_ptr<FCodeBuild> Start(std::vector<FProcessDesc> Commands);

	/**
	 * Logs the output that arrived, and starts the next command once one has succeeded. Returns the exit code once the
	 * build has finished (that of the command which failed, or 0), nullopt while it runs.
	 */
	std::optional<int32> Poll();

	/** Stops the build at once; Poll then reports it finished with a non-zero exit code. */
	void Cancel();

private:
	FCodeBuild() = default;

	/** Starts the next command; false (after logging why) if it cannot be started. */
	bool StartNext();
	/** Logs every complete line of Pending (and the rest too when bFinished). */
	void LogLines(bool bFinished);

	std::vector<FProcessDesc> Commands;
	size_t NumStarted = 0;
	std::unique_ptr<FProcess> Process;
	std::string Pending;
	bool bCancelled = false;
};
