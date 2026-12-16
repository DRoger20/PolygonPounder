/*
 * PolygonPounderHeaderTool --module NAME --source DIR --output DIR [--include-prefix TEXT] [--game]
 *
 * Writes the code behind the UCLASSes in a module's headers (see HeaderTool/CodeGenerator.h). The build of the engine's
 * own gameplay classes runs it, and the build of every game's C++ code, with --game (cmake/PPGameModule.cmake).
 */

#include "HeaderTool/CodeGenerator.h"

#include <cstdio>
#include <cstring>

int main(int ArgumentCount, char** Arguments)
{
	FHeaderToolOptions Options;
	bool bValid = true;
	for (int Index = 1; Index < ArgumentCount; ++Index)
	{
		const char* Argument = Arguments[Index];
		const char* Value = Index + 1 < ArgumentCount ? Arguments[Index + 1] : nullptr;
		if (std::strcmp(Argument, "--game") == 0)
		{
			Options.bGameModule = true;
			continue;
		}
		if (Value == nullptr)
		{
			bValid = false;
			break;
		}
		++Index;
		if (std::strcmp(Argument, "--module") == 0)
		{
			Options.ModuleName = Value;
		}
		else if (std::strcmp(Argument, "--source") == 0)
		{
			Options.SourceDir = Value;
		}
		else if (std::strcmp(Argument, "--output") == 0)
		{
			Options.OutputDir = Value;
		}
		else if (std::strcmp(Argument, "--include-prefix") == 0)
		{
			Options.IncludePrefix = Value;
		}
		else
		{
			bValid = false;
		}
	}
	if (!bValid || Options.ModuleName.empty() || Options.SourceDir.empty() || Options.OutputDir.empty())
	{
		std::fprintf(stderr,
					 "Usage: PolygonPounderHeaderTool --module NAME --source DIR --output DIR [--include-prefix TEXT] "
					 "[--game]\n");
		return 2;
	}
	const std::vector<std::string> Errors = RunHeaderTool(Options);
	for (const std::string& Error : Errors)
	{
		std::fprintf(stderr, "%s\n", Error.c_str());
	}
	return Errors.empty() ? 0 : 1;
}
