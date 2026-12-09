#include "Editor/ScriptBuild.h"

namespace
{
bool StartsWith(std::string_view Text, std::string_view Prefix)
{
	return Text.substr(0, Prefix.size()) == Prefix;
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
	const size_t Start = Line.find_first_not_of(" \t");
	const std::string_view Trimmed = Start == std::string_view::npos ? std::string_view() : Line.substr(Start);
	if (Line.find(": error ") != std::string_view::npos || StartsWith(Trimmed, "error "))
	{
		return ELogVerbosity::Error;
	}
	if (Line.find(": warning ") != std::string_view::npos || StartsWith(Trimmed, "warning "))
	{
		return ELogVerbosity::Warning;
	}
	return ELogVerbosity::Log;
}

std::unique_ptr<FScriptBuild> FScriptBuild::Start(const FProcessDesc& Command)
{
	std::string Error;
	std::unique_ptr<FProcess> Process = FProcess::Start(Command, &Error);
	if (!Process)
	{
		PP_LOG(Build, Error, "Cannot build the scripts: %s", Error.c_str());
		return nullptr;
	}
	std::unique_ptr<FScriptBuild> Build(new FScriptBuild());
	Build->Process = std::move(Process);
	return Build;
}

std::optional<int32> FScriptBuild::Poll()
{
	// Read before asking whether it finished, so output written just before the end is never left behind.
	Pending += Process->ReadOutput();
	const std::optional<int32> ExitCode = Process->GetExitCode();
	if (ExitCode)
	{
		Pending += Process->ReadOutput();
	}
	LogLines(ExitCode.has_value());
	return ExitCode;
}

void FScriptBuild::Cancel()
{
	Process->Kill();
}

void FScriptBuild::LogLines(bool bFinished)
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
