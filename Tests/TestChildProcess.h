#pragma once

#include "Platform/ExecutablePath.h"
#include "Platform/Process.h"

#include <string>
#include <vector>

/**
 * A command that starts this test program in its child mode (see TestMain.cpp): it writes each of Words on a line of
 * its own, then "done", and exits with ExitCode. Tests use it wherever a real program would run (a build, a tool).
 */
inline FProcessDesc MakeTestChild(int32 ExitCode, std::vector<std::string> Words)
{
	FProcessDesc Desc;
	const std::u8string Program = GetExecutablePath().u8string();
	Desc.Program = std::string(Program.begin(), Program.end());
	Desc.Arguments = {"--pp-child", std::to_string(ExitCode)};
	Desc.Arguments.insert(Desc.Arguments.end(), Words.begin(), Words.end());
	return Desc;
}
