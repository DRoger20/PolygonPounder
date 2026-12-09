#include "Core/Project.h"

#include "Core/AssetManager.h"

#include <optional>

namespace
{
/** A project relative path setting, normalised; a warning and nothing for anything else. */
std::optional<std::string> ReadPath(const FJson& Value, const std::string& Setting, std::vector<std::string>& Warnings)
{
	if (!Value.is_string())
	{
		Warnings.push_back(Setting + " must be a path string");
		return std::nullopt;
	}
	const std::string Text = Value.get<std::string>();
	std::optional<std::string> Normalized = FAssetManager::NormalizeReference(Text);
	if (!Normalized)
	{
		Warnings.push_back(Setting + " '" + Text + "' is not a path inside the project");
	}
	return Normalized;
}
} // namespace

FProjectLoadResult LoadProject(const FJson& Document)
{
	FProjectLoadResult Result;
	if (!Document.is_object())
	{
		Result.Error = "A project file must hold a JSON object";
		return Result;
	}
	const auto Format = Document.find("Format");
	if (Format == Document.end() || !Format->is_string() || Format->get<std::string>() != FProject::FormatName)
	{
		Result.Error = std::string("Not a project file: \"Format\" must be \"") + FProject::FormatName + "\"";
		return Result;
	}
	const auto Version = Document.find("Version");
	if (Version == Document.end() || !Version->is_number_integer())
	{
		Result.Error = "The project file has no integer \"Version\"";
		return Result;
	}
	if (Version->get<int64>() < 1 || Version->get<int64>() > FProject::FormatVersion)
	{
		Result.Error = "Unsupported project file version " + std::to_string(Version->get<int64>()) +
					   " (this engine reads up to " + std::to_string(FProject::FormatVersion) + ")";
		return Result;
	}

	Result.bSuccess = true;
	FProject& Project = Result.Project;
	for (const auto& [Key, Value] : Document.items())
	{
		if (Key == "Format" || Key == "Version")
		{
			continue;
		}
		if (Key == "Name")
		{
			if (Value.is_string())
			{
				Project.Name = Value.get<std::string>();
			}
			else
			{
				Result.Warnings.push_back("Name must be a string");
			}
		}
		else if (Key == "StartScene")
		{
			if (std::optional<std::string> Path = ReadPath(Value, "StartScene", Result.Warnings))
			{
				Project.StartScene = std::move(*Path);
			}
		}
		else if (Key == "ScriptProject")
		{
			if (std::optional<std::string> Path = ReadPath(Value, "ScriptProject", Result.Warnings))
			{
				Project.ScriptProject = std::move(*Path);
			}
		}
		else if (Key == "ScriptAssemblies")
		{
			if (!Value.is_array())
			{
				Result.Warnings.push_back("ScriptAssemblies must be a list of paths");
				continue;
			}
			for (size_t Index = 0; Index < Value.size(); ++Index)
			{
				const std::string Setting = "ScriptAssemblies[" + std::to_string(Index) + "]";
				if (std::optional<std::string> Path = ReadPath(Value[Index], Setting, Result.Warnings))
				{
					Project.ScriptAssemblies.push_back(std::move(*Path));
				}
			}
		}
		else
		{
			Result.Warnings.push_back("Unknown setting '" + Key + "'");
		}
	}
	return Result;
}

FProjectLoadResult LoadProjectFile(const std::filesystem::path& File)
{
	std::string Error;
	const std::optional<FJson> Document = LoadJsonFile(File, &Error);
	if (!Document)
	{
		FProjectLoadResult Result;
		Result.Error = std::move(Error);
		return Result;
	}
	return LoadProject(*Document);
}

FJson SaveProject(const FProject& Project)
{
	FJson Document = FJson::object();
	Document["Format"] = FProject::FormatName;
	Document["Version"] = FProject::FormatVersion;
	Document["Name"] = Project.Name;
	if (!Project.StartScene.empty())
	{
		Document["StartScene"] = Project.StartScene;
	}
	if (!Project.ScriptProject.empty())
	{
		Document["ScriptProject"] = Project.ScriptProject;
	}
	FJson Assemblies = FJson::array();
	for (const std::string& Assembly : Project.ScriptAssemblies)
	{
		Assemblies.push_back(Assembly);
	}
	Document["ScriptAssemblies"] = std::move(Assemblies);
	return Document;
}
