#include "Core/Project.h"

#include "Core/AssetManager.h"

#include <algorithm>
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

bool IsIdentifier(const std::string& Text)
{
	constexpr const char* Allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
	return !Text.empty() && Text.find_first_not_of(Allowed) == std::string::npos && (Text[0] < '0' || Text[0] > '9');
}

/** A string member of an object in a list setting, or nullptr after a warning. */
const FJson*
FindString(const FJson& Entry, const char* Name, const std::string& Setting, std::vector<std::string>& Warnings)
{
	const auto Found = Entry.find(Name);
	if (Found == Entry.end() || !Found->is_string() || Found->get<std::string>().empty())
	{
		Warnings.push_back(Setting + "." + Name + " must be a string that is not empty");
		return nullptr;
	}
	return &*Found;
}

/** Reads the "Input" setting into Out, leaving out the entries that are wrong. */
void ReadInput(const FJson& Value, FProjectInput& Out, std::vector<std::string>& Warnings)
{
	if (!Value.is_object())
	{
		Warnings.push_back("Input must be an object");
		return;
	}
	for (const auto& [Key, List] : Value.items())
	{
		if (Key != "Actions" && Key != "Axes")
		{
			Warnings.push_back("Unknown setting 'Input." + Key + "'");
			continue;
		}
		if (!List.is_array())
		{
			Warnings.push_back("Input." + Key + " must be a list");
			continue;
		}
		const bool bAxes = Key == "Axes";
		for (size_t Index = 0; Index < List.size(); ++Index)
		{
			const FJson& Entry = List[Index];
			const std::string Setting = "Input." + Key + "[" + std::to_string(Index) + "]";
			if (!Entry.is_object())
			{
				Warnings.push_back(Setting + " must be an object");
				continue;
			}
			for (const auto& [Member, MemberValue] : Entry.items())
			{
				if (Member != "Name" && Member != "Key" && (!bAxes || Member != "Scale"))
				{
					Warnings.push_back("Unknown setting '" + Setting + "." + Member + "'");
				}
			}
			const FJson* Name = FindString(Entry, "Name", Setting, Warnings);
			const FJson* KeyName = FindString(Entry, "Key", Setting, Warnings);
			if (Name == nullptr || KeyName == nullptr)
			{
				continue;
			}
			if (!bAxes)
			{
				Out.Actions.push_back({Name->get<std::string>(), KeyName->get<std::string>()});
				continue;
			}
			FInputAxisKey& Axis = Out.Axes.emplace_back();
			Axis.Name = Name->get<std::string>();
			Axis.Key = KeyName->get<std::string>();
			if (const auto Scale = Entry.find("Scale"); Scale != Entry.end())
			{
				if (Scale->is_number())
				{
					Axis.Scale = Scale->get<float>();
				}
				else
				{
					Warnings.push_back(Setting + ".Scale must be a number");
				}
			}
		}
	}
}

/** Reads the "Window" setting into Out, keeping the default of each value that is missing or wrong. */
void ReadWindow(const FJson& Value, FProjectWindow& Out, std::vector<std::string>& Warnings)
{
	if (!Value.is_object())
	{
		Warnings.push_back("Window must be an object");
		return;
	}
	for (const auto& [Key, Setting] : Value.items())
	{
		if (Key == "Title")
		{
			if (Setting.is_string())
			{
				Out.Title = Setting.get<std::string>();
			}
			else
			{
				Warnings.push_back("Window.Title must be a string");
			}
		}
		else if (Key == "Width" || Key == "Height")
		{
			if (Setting.is_number_integer() && Setting.get<int64>() >= 1 &&
				Setting.get<int64>() <= FProjectWindow::MaxSize)
			{
				(Key == "Width" ? Out.Width : Out.Height) = static_cast<int32>(Setting.get<int64>());
			}
			else
			{
				Warnings.push_back("Window." + Key + " must be a whole number from 1 to " +
								   std::to_string(FProjectWindow::MaxSize));
			}
		}
		else if (Key == "Fullscreen" || Key == "Resizable")
		{
			if (Setting.is_boolean())
			{
				(Key == "Fullscreen" ? Out.bFullscreen : Out.bResizable) = Setting.get<bool>();
			}
			else
			{
				Warnings.push_back("Window." + Key + " must be true or false");
			}
		}
		else
		{
			Warnings.push_back("Unknown setting 'Window." + Key + "'");
		}
	}
}

/** Reads the "Rendering" setting into Out, keeping the default of each value that is missing or wrong. */
void ReadRendering(const FJson& Value, FProjectRendering& Out, std::vector<std::string>& Warnings)
{
	if (!Value.is_object())
	{
		Warnings.push_back("Rendering must be an object");
		return;
	}
	for (const auto& [Key, Setting] : Value.items())
	{
		const int64 Number = Setting.is_number_integer() ? Setting.get<int64>() : -1;
		if (Key == "AntiAliasing")
		{
			if (Number == 1 || Number == 2 || Number == 4 || Number == 8)
			{
				Out.AntiAliasing = static_cast<int32>(Number);
			}
			else
			{
				Warnings.push_back("Rendering.AntiAliasing must be 1, 2, 4 or 8");
			}
		}
		else if (Key == "ShadowMapSize")
		{
			if (Number >= 0 && Number <= FProjectRendering::MaxShadowMapSize)
			{
				Out.ShadowMapSize = static_cast<int32>(Number);
			}
			else
			{
				Warnings.push_back("Rendering.ShadowMapSize must be a whole number from 0 to " +
								   std::to_string(FProjectRendering::MaxShadowMapSize));
			}
		}
		else
		{
			Warnings.push_back("Unknown setting 'Rendering." + Key + "'");
		}
	}
}

/** Reads the "ExportIgnore" setting into Out, leaving out the entries that are wrong. */
void ReadExportIgnore(const FJson& Value, std::vector<std::string>& Out, std::vector<std::string>& Warnings)
{
	if (!Value.is_array())
	{
		Warnings.push_back("ExportIgnore must be a list of names and paths");
		return;
	}
	for (size_t Index = 0; Index < Value.size(); ++Index)
	{
		const std::string Setting = "ExportIgnore[" + std::to_string(Index) + "]";
		std::string Pattern = Value[Index].is_string() ? Value[Index].get<std::string>() : std::string();
		std::replace(Pattern.begin(), Pattern.end(), '\\', '/');
		// "Drafts/" is a name too: that of a folder.
		while (Pattern.ends_with('/'))
		{
			Pattern.pop_back();
		}
		if (Pattern.empty())
		{
			Warnings.push_back(Setting + " must be a name or a path in the project");
			continue;
		}
		Out.push_back(std::move(Pattern));
	}
}

FJson SaveInput(const FProjectInput& Input)
{
	FJson Actions = FJson::array();
	for (const FInputActionKey& Action : Input.Actions)
	{
		Actions.push_back({{"Name", Action.Name}, {"Key", Action.Key}});
	}
	FJson Axes = FJson::array();
	for (const FInputAxisKey& Axis : Input.Axes)
	{
		Axes.push_back({{"Name", Axis.Name}, {"Key", Axis.Key}, {"Scale", Axis.Scale}});
	}
	return {{"Actions", std::move(Actions)}, {"Axes", std::move(Axes)}};
}

FJson SaveWindow(const FProjectWindow& Window)
{
	FJson Document = FJson::object();
	if (!Window.Title.empty())
	{
		Document["Title"] = Window.Title;
	}
	Document["Width"] = Window.Width;
	Document["Height"] = Window.Height;
	Document["Fullscreen"] = Window.bFullscreen;
	Document["Resizable"] = Window.bResizable;
	return Document;
}

/** The project as a document; with bWithDefaults, also the groups and lists that are as they are without any. */
FJson MakeDocument(const FProject& Project, bool bWithDefaults)
{
	FJson Document = FJson::object();
	Document["Format"] = FProject::FormatName;
	Document["Version"] = FProject::FormatVersion;
	Document["Name"] = Project.Name;
	if (!Project.StartScene.empty())
	{
		Document["StartScene"] = Project.StartScene;
	}
	if (!Project.LoadingScene.empty())
	{
		Document["LoadingScene"] = Project.LoadingScene;
	}
	if (!Project.GameModule.empty())
	{
		Document["GameModule"] = Project.GameModule;
	}
	if (!Project.GameMode.empty())
	{
		Document["GameMode"] = Project.GameMode;
	}
	if (!Project.GameInstance.empty())
	{
		Document["GameInstance"] = Project.GameInstance;
	}
	if (bWithDefaults || Project.Input != FProjectInput{})
	{
		Document["Input"] = SaveInput(Project.Input);
	}
	if (!Project.ScriptProject.empty())
	{
		Document["ScriptProject"] = Project.ScriptProject;
	}
	Document["ScriptAssemblies"] = Project.ScriptAssemblies;
	if (bWithDefaults || Project.Window != FProjectWindow{})
	{
		Document["Window"] = SaveWindow(Project.Window);
	}
	if (bWithDefaults || Project.Rendering != FProjectRendering{})
	{
		Document["Rendering"] = {{"AntiAliasing", Project.Rendering.AntiAliasing},
								 {"ShadowMapSize", Project.Rendering.ShadowMapSize}};
	}
	if (!Project.Icon.empty())
	{
		Document["Icon"] = Project.Icon;
	}
	if (bWithDefaults || !Project.ExportIgnore.empty())
	{
		Document["ExportIgnore"] = Project.ExportIgnore;
	}
	return Document;
}

/** Makes the changes in Document that lead from Before to After, all three of them objects. */
void ApplyChanges(FJson& Document, const FJson& Before, const FJson& After)
{
	for (const auto& [Key, Value] : Before.items())
	{
		if (!After.contains(Key))
		{
			Document.erase(Key);
		}
	}
	for (const auto& [Key, Value] : After.items())
	{
		const auto Old = Before.find(Key);
		if (Old != Before.end() && *Old == Value)
		{
			continue;
		}
		FJson& Target = Document[Key];
		if (Old == Before.end() || !Old->is_object() || !Value.is_object())
		{
			Target = Value;
			continue;
		}
		if (!Target.is_object())
		{
			Target = FJson::object();
		}
		ApplyChanges(Target, *Old, Value);
	}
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
		else if (Key == "StartScene" || Key == "LoadingScene")
		{
			if (std::optional<std::string> Path = ReadPath(Value, Key.c_str(), Result.Warnings))
			{
				(Key == "StartScene" ? Project.StartScene : Project.LoadingScene) = std::move(*Path);
			}
		}
		else if (Key == "GameModule")
		{
			// A file and a build target are named after it.
			if (Value.is_string() && IsIdentifier(Value.get<std::string>()))
			{
				Project.GameModule = Value.get<std::string>();
			}
			else
			{
				Result.Warnings.push_back("GameModule must be a name of letters, digits and underscores");
			}
		}
		else if (Key == "GameMode" || Key == "GameInstance")
		{
			// A class name, without its prefix.
			if (Value.is_string() && IsIdentifier(Value.get<std::string>()))
			{
				(Key == "GameMode" ? Project.GameMode : Project.GameInstance) = Value.get<std::string>();
			}
			else
			{
				Result.Warnings.push_back(Key + " must be the name of a C++ class");
			}
		}
		else if (Key == "Input")
		{
			ReadInput(Value, Project.Input, Result.Warnings);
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
		else if (Key == "Window")
		{
			ReadWindow(Value, Project.Window, Result.Warnings);
		}
		else if (Key == "Rendering")
		{
			ReadRendering(Value, Project.Rendering, Result.Warnings);
		}
		else if (Key == "Icon")
		{
			if (std::optional<std::string> Path = ReadPath(Value, "Icon", Result.Warnings))
			{
				Project.Icon = std::move(*Path);
			}
		}
		else if (Key == "ExportIgnore")
		{
			ReadExportIgnore(Value, Project.ExportIgnore, Result.Warnings);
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
	return MakeDocument(Project, false);
}

void ApplyProjectChanges(FJson& Document, const FProject& Before, const FProject& After)
{
	ApplyChanges(Document, MakeDocument(Before, true), MakeDocument(After, true));
}
