#pragma once

#include "Core/CoreTypes.h"
#include "Core/FileWatcher.h"

#include <filesystem>
#include <optional>
#include <string>

/**
 * A window that edits files of the project, one at a time: what the Material Editor and its sisters have in common. It
 * asks before changes are lost, takes a file anew that another program has written, and has an undo history of its own,
 * whose shortcuts, and Ctrl+S, are its while it has the keyboard.
 */
class FAssetEditor
{
public:
	virtual ~FAssetEditor() = default;

	FAssetEditor(const FAssetEditor&) = delete;
	FAssetEditor& operator=(const FAssetEditor&) = delete;

	/**
	 * Opens a file, by its path in the project, and brings the window to the front. If another one has changes that are
	 * not saved, the window asks about them first. Why a file cannot be opened is logged.
	 */
	void Open(const std::string& InReference);

	bool IsOpen() const { return bOpen; }
	/** The file that is open, as a path in the project. */
	const std::string& GetReference() const { return Reference; }
	virtual bool IsModified() const = 0;

	/** Writes the file; if it cannot, it says why in the log and returns false. */
	bool Save();
	/** Closes the window, and changes that are not saved are lost. */
	void Close();

	/** Draws the window while it is open. True once after the file was saved. */
	bool Draw(double DeltaSeconds);

	/** How often the window looks whether the file changed on disk, in seconds. */
	static constexpr double WatchSeconds = 1.0;

protected:
	/** Title is the window's, and its ImGui name. */
	FAssetEditor(std::string InTitle, std::filesystem::path InProjectRoot);

	/** Reads a file in place of the one that is open. If it cannot, it says why and nothing changes. */
	virtual bool Load(const std::filesystem::path& File, std::string& OutError) = 0;
	virtual bool Write(const std::filesystem::path& File, std::string& OutError) = 0;
	/** Lets go of all that the open file needed. */
	virtual void Unload() {}

	/** What is beside the buttons of all asset editors, on their line. */
	virtual void DrawToolbar() {}
	virtual void DrawContent(double DeltaSeconds) = 0;

	virtual bool CanUndo() const = 0;
	virtual bool CanRedo() const = 0;
	virtual void Undo() = 0;
	virtual void Redo() = 0;
	/** Makes what was changed a step of the history (TEditHistory::Commit). Not called while IsDragging. */
	virtual void Commit() = 0;
	/** Whether the mouse does something that is no ImGui item, and one change as long as it goes on. */
	virtual bool IsDragging() const { return false; }

	const std::filesystem::path ProjectRoot;

private:
	void OpenNow(const std::string& InReference);
	void DrawButtons();
	void HandleShortcuts();
	void DrawUnsavedPopup();

	const std::string Title;
	/** Modal windows are known by their names alone, so each asset editor has one of its own. */
	const std::string UnsavedPopupName;
	std::string Reference;
	std::optional<FFileWatcher> Watcher;
	double SecondsSinceWatch = 0.0;
	/** What the window does once the user has said what becomes of the changes: opens a file, or closes if it is empty.
	 */
	std::optional<std::string> Pending;
	bool bAsk = false;
	bool bOpen = false;
	bool bFocus = false;
	bool bSaved = false;
};
