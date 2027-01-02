#pragma once

#include "Core/FileWatcher.h"
#include "Core/Project.h"

#include <filesystem>
#include <string>
#include <vector>

/**
 * A project's Project.json as the editor changes it: each change is written to the file at once, and can be undone.
 * Only what changed is written (ApplyProjectChanges), so what people wrote into the file by hand stays, also what they
 * write while it is open here.
 */
class FProjectSettings
{
public:
	/** Reads the project's file. A project without one has the defaults, and gets a file with the first change. */
	explicit FProjectSettings(const std::filesystem::path& ProjectRoot);

	/** Reads the file again, which leaves nothing to undo. */
	void Reload();

	/**
	 * Reads the file again if it changed on disk since it was read or written here (see FFileWatcher; call it about
	 * once a second). True if it did.
	 */
	bool ReloadIfChanged();

	const FProject& Get() const { return Project; }

	/** Why the file cannot be read, and so not changed either; empty if it can. */
	const std::string& GetProblem() const { return Problem; }

	/** What is wrong in the file, setting by setting (FProjectLoadResult::Warnings). It stays there until changed. */
	const std::vector<std::string>& GetWarnings() const { return Warnings; }

	/**
	 * Makes the project's settings those of Wanted, in the file too. Paths are normalised. False, with the reason in
	 * OutError, if one of them cannot be saved, such as a path that leads out of the project, or if the file cannot be
	 * written; then nothing changes.
	 */
	bool Change(const FProject& Wanted, std::string& OutError);

	bool CanUndo() const { return !UndoSteps.empty(); }
	bool CanRedo() const { return !RedoSteps.empty(); }
	/** Takes the last change back, in the file too. False if there is none, or as for Change. */
	bool Undo(std::string& OutError);
	bool Redo(std::string& OutError);

private:
	/** Writes what differs between Project and Wanted into the file, and takes the project as the file then has it. */
	bool Write(const FProject& Wanted, std::string& OutError);
	/** Undo or redo: goes to the last of From, and remembers in To where it came from. */
	bool Step(std::vector<FProject>& From, std::vector<FProject>& To, std::string& OutError);

	/** Lets one of the lists of steps lead back to Before, now that the project was to become Wanted. */
	void Remember(std::vector<FProject>& Steps, FProject Before, const FProject& Wanted);

	std::filesystem::path File;
	FFileWatcher Watcher;
	FProject Project;
	std::string Problem;
	std::vector<std::string> Warnings;
	/** The project before each change that can be taken back, and after each that was. */
	std::vector<FProject> UndoSteps;
	std::vector<FProject> RedoSteps;
};
