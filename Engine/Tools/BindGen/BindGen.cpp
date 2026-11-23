/*
 * PolygonPounderBindGen <output.cs>
 *
 * Writes the C# component and enum bindings for every engine type (see ScriptBindingGenerator.h). The file is only
 * rewritten when its contents change, so an unchanged engine does not trigger a managed rebuild.
 */

#include "Core/EngineTypes.h"
#include "Scripting/ScriptBindingGenerator.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

int main(int ArgumentCount, char** Arguments)
{
	if (ArgumentCount != 2)
	{
		std::fprintf(stderr, "Usage: PolygonPounderBindGen <output.cs>\n");
		return 2;
	}
	const std::filesystem::path OutputPath(Arguments[1]);

	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	std::string Source;
	std::string Error;
	if (!GenerateScriptBindings(Types, Source, Error))
	{
		std::fprintf(stderr, "PolygonPounderBindGen: %s\n", Error.c_str());
		return 1;
	}

	{
		std::ifstream Existing(OutputPath, std::ios::binary);
		if (Existing)
		{
			const std::string Current{std::istreambuf_iterator<char>(Existing), std::istreambuf_iterator<char>()};
			if (Current == Source)
			{
				return 0;
			}
		}
	}

	std::error_code CreateError;
	std::filesystem::create_directories(OutputPath.parent_path(), CreateError);
	std::ofstream Output(OutputPath, std::ios::binary | std::ios::trunc);
	Output.write(Source.data(), static_cast<std::streamsize>(Source.size()));
	if (!Output)
	{
		std::fprintf(stderr, "PolygonPounderBindGen: cannot write %s\n", Arguments[1]);
		return 1;
	}
	return 0;
}
