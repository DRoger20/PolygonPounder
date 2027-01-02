#include "Editor/GameBuild.h"

#include "Core/Json.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <optional>
#include <system_error>

namespace
{
constexpr const char* FormatName = "PolygonPounderGameBuild";
constexpr int32 FormatVersion = 1;

bool ReadString(const FJson& Document, const char* Key, std::string& Out)
{
	const auto Found = Document.find(Key);
	if (Found == Document.end() || !Found->is_string())
	{
		return false;
	}
	Out = Found->get<std::string>();
	return true;
}

bool ReadStrings(const FJson& Document, const char* Key, std::vector<std::string>& Out)
{
	const auto Found = Document.find(Key);
	if (Found == Document.end() || !Found->is_array())
	{
		return false;
	}
	for (const FJson& Item : *Found)
	{
		if (!Item.is_string())
		{
			return false;
		}
		Out.push_back(Item.get<std::string>());
	}
	return true;
}

/** True if CMake has prepared BuildFolder for a project somewhere else, as after the project was moved or copied. */
bool IsFromElsewhere(const std::filesystem::path& BuildFolder, const std::filesystem::path& ProjectRoot)
{
	constexpr std::string_view Key = "CMAKE_HOME_DIRECTORY:INTERNAL=";
	std::ifstream Cache(BuildFolder / "CMakeCache.txt");
	for (std::string Line; std::getline(Cache, Line);)
	{
		if (Line.starts_with(Key))
		{
			std::error_code Error;
			return !std::filesystem::equivalent(PathFromUtf8(Line.substr(Key.size())), ProjectRoot, Error) || Error;
		}
	}
	return false;
}
} // namespace

bool LoadGameBuildSettings(const std::filesystem::path& File, FGameBuildSettings& OutSettings, std::string& OutError)
{
	const std::optional<FJson> Document = LoadJsonFile(File, &OutError);
	if (!Document)
	{
		return false;
	}
	std::string Format;
	const auto Version = Document->find("Version");
	if (!ReadString(*Document, "Format", Format) || Format != FormatName || Version == Document->end() ||
		*Version != FormatVersion)
	{
		OutError = "it does not describe how to compile games";
		return false;
	}
	FGameBuildSettings Settings;
	if (!ReadString(*Document, "CMake", Settings.CMake) || !ReadString(*Document, "Name", Settings.Name) ||
		!ReadStrings(*Document, "Configure", Settings.ConfigureArguments) ||
		!ReadStrings(*Document, "Build", Settings.BuildArguments) ||
		!ReadStrings(*Document, "NoServers", Settings.NoServersArguments))
	{
		OutError = "it lacks settings";
		return false;
	}
	ReadString(*Document, "ShaderCompiler", Settings.ShaderCompiler);
	Settings.EngineFile = File.parent_path() / "PolygonPounder.cmake";
	OutSettings = std::move(Settings);
	return true;
}

std::vector<FProcessDesc> MakeGameBuildCommands(const FGameBuildSettings& Settings,
												const std::filesystem::path& ProjectRoot)
{
	const std::string BuildFolder = "Intermediate/" + Settings.Name;

	// Every time, since the game may have new files, and this engine may have moved. It takes a moment when nothing has
	// changed.
	FProcessDesc Configure;
	Configure.Program = Settings.CMake;
	Configure.WorkingDirectory = ProjectRoot;
	Configure.Arguments = {"-S", ".", "-B", BuildFolder, "--log-level=WARNING"};
	if (IsFromElsewhere(ProjectRoot / BuildFolder, ProjectRoot))
	{
		Configure.Arguments.push_back("--fresh");
	}
	Configure.Arguments.insert(
		Configure.Arguments.end(), Settings.ConfigureArguments.begin(), Settings.ConfigureArguments.end());
	Configure.Arguments.push_back("-DPP_ENGINE=" + PathToUtf8(Settings.EngineFile));

	FProcessDesc Build;
	Build.Program = Settings.CMake;
	Build.WorkingDirectory = ProjectRoot;
	Build.Arguments = {"--build", BuildFolder};
	Build.Arguments.insert(Build.Arguments.end(), Settings.BuildArguments.begin(), Settings.BuildArguments.end());
	if (!Settings.bKeepBuildServers)
	{
		Build.Arguments.insert(
			Build.Arguments.end(), Settings.NoServersArguments.begin(), Settings.NoServersArguments.end());
	}
	return {std::move(Configure), std::move(Build)};
}
