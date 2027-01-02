#include "Editor/ProjectSettings.h"

#include "Core/GameExport.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Core/SaveGameStore.h"

#include <algorithm>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
bool Exists(const std::filesystem::path& File)
{
	std::error_code Error;
	return std::filesystem::exists(File, Error);
}

std::string ToLowerCase(std::string Text)
{
	std::transform(
		Text.begin(),
		Text.end(),
		Text.begin(),
		[](char Character)
		{ return Character >= 'A' && Character <= 'Z' ? static_cast<char>(Character - 'A' + 'a') : Character; });
	return Text;
}
} // namespace

FProjectSettings::FProjectSettings(const std::filesystem::path& ProjectRoot)
	: File(ProjectRoot / FProject::FileName), Watcher({File})
{
	Reload();
}

void FProjectSettings::Reload()
{
	// Before reading, so that what is written meanwhile is a change.
	Watcher.Reset();
	FProjectLoadResult Loaded;
	if (Exists(File))
	{
		Loaded = LoadProjectFile(File);
	}
	Project = std::move(Loaded.Project);
	Problem = std::move(Loaded.Error);
	Warnings = std::move(Loaded.Warnings);
	UndoSteps.clear();
	RedoSteps.clear();
}

bool FProjectSettings::ReloadIfChanged()
{
	if (!Watcher.Poll())
	{
		return false;
	}
	Reload();
	return true;
}

bool FProjectSettings::Change(const FProject& Wanted, std::string& OutError)
{
	// What the file would not give back is refused.
	FProjectLoadResult Checked = LoadProject(SaveProject(Wanted));
	if (!Checked.Warnings.empty())
	{
		OutError = Checked.Warnings.front();
		return false;
	}
	if (Checked.Project == Project)
	{
		return true;
	}
	FProject Before = Project;
	if (!Write(Checked.Project, OutError))
	{
		return false;
	}
	RedoSteps.clear();
	Remember(UndoSteps, std::move(Before), Checked.Project);
	return true;
}

bool FProjectSettings::Undo(std::string& OutError)
{
	return Step(UndoSteps, RedoSteps, OutError);
}

bool FProjectSettings::Redo(std::string& OutError)
{
	return Step(RedoSteps, UndoSteps, OutError);
}

bool FProjectSettings::Step(std::vector<FProject>& From, std::vector<FProject>& To, std::string& OutError)
{
	if (From.empty())
	{
		OutError = "There is no change";
		return false;
	}
	FProject Before = Project;
	const FProject Wanted = From.back();
	if (!Write(Wanted, OutError))
	{
		return false;
	}
	From.pop_back();
	Remember(To, std::move(Before), Wanted);
	return true;
}

void FProjectSettings::Remember(std::vector<FProject>& Steps, FProject Before, const FProject& Wanted)
{
	if (Project == Wanted)
	{
		Steps.push_back(std::move(Before));
		return;
	}
	// The file had changes that were not known here, and no step from here may take those back.
	UndoSteps.clear();
	RedoSteps.clear();
}

bool FProjectSettings::Write(const FProject& Wanted, std::string& OutError)
{
	// The file as it is now, which may have changed since it was read.
	FJson Document = SaveProject(FProject{});
	if (Exists(File))
	{
		std::string JsonError;
		std::optional<FJson> Read = LoadJsonFile(File, &JsonError);
		if (const std::string Reason = Read ? LoadProject(*Read).Error : JsonError; !Reason.empty())
		{
			OutError = std::string("Cannot read ") + FProject::FileName + ": " + Reason;
			return false;
		}
		Document = std::move(*Read);
	}
	ApplyProjectChanges(Document, Project, Wanted);
	if (!SaveJsonFile(File, Document))
	{
		OutError = std::string("Cannot write ") + FProject::FileName;
		return false;
	}
	Watcher.Reset();
	FProjectLoadResult Saved = LoadProject(Document);
	Project = std::move(Saved.Project);
	Problem.clear();
	Warnings = std::move(Saved.Warnings);
	return true;
}

std::vector<std::string> ListProjectFiles(const std::filesystem::path& ProjectRoot,
										  std::initializer_list<std::string_view> Endings)
{
	std::vector<std::string> Files;
	std::error_code Error;
	for (auto It = std::filesystem::recursive_directory_iterator(
			 ProjectRoot, std::filesystem::directory_options::skip_permission_denied, Error);
		 !Error && It != std::filesystem::recursive_directory_iterator();
		 It.increment(Error))
	{
		const std::filesystem::path& Path = It->path();
		const std::string Name = PathToUtf8(Path.filename());
		std::error_code TypeError;
		if (It->is_directory(TypeError))
		{
			const bool bMade = Name == "bin" || Name == "obj" || Name == IntermediateFolderName || Name == "Binaries" ||
							   (Name == SavedFolderName && It.depth() == 0) || Exists(Path / GameExportManifestName);
			if (bMade || Name.starts_with('.'))
			{
				It.disable_recursion_pending();
			}
			continue;
		}
		const std::string LowerName = ToLowerCase(Name);
		const bool bWanted = std::any_of(Endings.begin(),
										 Endings.end(),
										 [&LowerName](std::string_view Ending) { return LowerName.ends_with(Ending); });
		if (bWanted && !Name.starts_with('.'))
		{
			Files.push_back(PathToUtf8(Path.lexically_relative(ProjectRoot)));
		}
	}
	std::sort(Files.begin(), Files.end());
	return Files;
}
