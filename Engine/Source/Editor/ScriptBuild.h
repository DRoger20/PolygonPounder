#pragma once

#include "Core/CoreTypes.h"
#include "Core/Log.h"
#include "Platform/Process.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

/**
 * How a line of build output is logged: Error for errors and Warning for warnings as MSBuild and the C# compiler write
 * them ("File.cs(3,5): error CS1002: ...", "error MSB1009: ..."), Log for the rest.
 */
ELogVerbosity ClassifyBuildLine(std::string_view Line);

/**
 * A build running in the background, such as dotnet build on a game's script project. Its output goes to the log
 * line by line as it arrives (category Build), each line at the verbosity ClassifyBuildLine gives it. Destroying a
 * build that still runs cancels it.
 */
class FScriptBuild
{
public:
	/** Starts the build command; nullptr (after logging why) if it cannot be started. */
	static std::unique_ptr<FScriptBuild> Start(const FProcessDesc& Command);

	/** Logs the output that arrived. Returns the exit code once the build has finished, nullopt while it runs. */
	std::optional<int32> Poll();

	/** Stops the build at once; Poll then reports it finished with a non-zero exit code. */
	void Cancel();

private:
	FScriptBuild() = default;

	/** Logs every complete line of Pending (and the rest too when bFinished). */
	void LogLines(bool bFinished);

	std::unique_ptr<FProcess> Process;
	std::string Pending;
};
