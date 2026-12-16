#include "Editor/CodeBuild.h"

#include <utility>

namespace
{
/** True if the line reports a problem of this kind, "error" or "warning". */
bool Reports(std::string_view Line, std::string_view Kind)
{
	const size_t Start = Line.find_first_not_of(" \t");
	const std::string_view Trimmed = Start == std::string_view::npos ? std::string_view() : Line.substr(Start);
	const std::string Word(Kind);
	// "error CS1002: ..." or "error: ..." after a place, or at the start; GCC and MSVC also have fatal ones.
	for (const std::string& Mark : {Word + " ", Word + ":", "fatal " + Word})
	{
		if (Trimmed.starts_with(Mark) || Line.find(": " + Mark) != std::string_view::npos)
		{
			return true;
		}
	}
	const std::string CMake = Kind == "error" ? "CMake Error" : "CMake Warning";
	return Trimmed.starts_with(CMake);
}

void LogBuildLine(std::string_view Line)
{
	if (!Line.empty() && Line.back() == '\r')
	{
		Line.remove_suffix(1);
	}
	if (Line.find_first_not_of(" \t") == std::string_view::npos)
	{
		return;
	}
	FLog::Logf(ClassifyBuildLine(Line), "Build", "%.*s", static_cast<int>(Line.size()), Line.data());
}
} // namespace

ELogVerbosity ClassifyBuildLine(std::string_view Line)
{
	if (Reports(Line, "error"))
	{
		return ELogVerbosity::Error;
	}
	return Reports(Line, "warning") ? ELogVerbosity::Warning : ELogVerbosity::Log;
}

std::unique_ptr<FCodeBuild> FCodeBuild::Start(std::vector<FProcessDesc> Commands)
{
	std::unique_ptr<FCodeBuild> Build(new FCodeBuild());
	Build->Commands = std::move(Commands);
	return !Build->Commands.empty() && Build->StartNext() ? std::move(Build) : nullptr;
}

bool FCodeBuild::StartNext()
{
	std::string Error;
	std::unique_ptr<FProcess> Next = FProcess::Start(Commands[NumStarted], &Error);
	if (!Next)
	{
		PP_LOG(Build, Error, "Cannot compile the code: %s", Error.c_str());
		return false;
	}
	Process = std::move(Next);
	++NumStarted;
	return true;
}

std::optional<int32> FCodeBuild::Poll()
{
	// Read before asking whether it finished, so output written just before the end is never left behind.
	Pending += Process->ReadOutput();
	const std::optional<int32> ExitCode = Process->GetExitCode();
	if (ExitCode)
	{
		Pending += Process->ReadOutput();
	}
	LogLines(ExitCode.has_value());
	if (ExitCode == 0 && !bCancelled && NumStarted < Commands.size())
	{
		constexpr int32 CannotStart = 1;
		return StartNext() ? std::nullopt : std::optional<int32>(CannotStart);
	}
	return ExitCode;
}

void FCodeBuild::Cancel()
{
	bCancelled = true;
	Process->Kill();
}

void FCodeBuild::LogLines(bool bFinished)
{
	size_t LineStart = 0;
	for (size_t End = Pending.find('\n'); End != std::string::npos; End = Pending.find('\n', LineStart))
	{
		LogBuildLine(std::string_view(Pending).substr(LineStart, End - LineStart));
		LineStart = End + 1;
	}
	Pending.erase(0, LineStart);
	if (bFinished)
	{
		LogBuildLine(Pending);
		Pending.clear();
	}
}
