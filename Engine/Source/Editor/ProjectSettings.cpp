#include "Editor/ProjectSettings.h"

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
