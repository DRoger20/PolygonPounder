#pragma once

#include "Core/CoreTypes.h"

#include <filesystem>
#include <string>
#include <vector>

class FWindow;

/** A choice of files a dialog offers, such as Name "Scene" and Extensions "json" (comma separated, no dots). */
struct FFileDialogFilter
{
	std::string Name;
	std::string Extensions;
};

struct FFileDialogDesc
{
	/** Without any, every file can be chosen. */
	std::vector<FFileDialogFilter> Filters;
	/** The folder the dialog opens in; empty for the system's choice (often the last folder used). */
	std::filesystem::path DefaultFolder;
	/** Save dialogs: the file name the dialog suggests. UTF-8. */
	std::string DefaultName;
	/** The window the dialog belongs to (it stays in front of it), or null. */
	FWindow* Parent = nullptr;
};

enum class EFileDialogResult : uint8
{
	/** The user chose a file (or a folder). */
	Chosen,
	/** The user closed the dialog without choosing. */
	Cancelled,
	/** No dialog could be shown (no desktop portal on Linux, no window system); FFileDialogChoice::Error says why. */
	Failed,
};

struct FFileDialogChoice
{
	EFileDialogResult Result = EFileDialogResult::Failed;
	/** The chosen file or folder, an absolute path, when Result is Chosen. */
	std::filesystem::path Path;
	std::string Error;
};

/**
 * The operating system's own file dialogs (nativefiledialog-extended: the Windows file dialog, NSOpenPanel and
 * NSSavePanel, or xdg-desktop-portal on Linux). They are modal and block until the user is done, so show them between
 * frames, not while one is being built. A save dialog asks before overwriting an existing file.
 */
FFileDialogChoice ShowOpenFileDialog(const FFileDialogDesc& Desc);
FFileDialogChoice ShowSaveFileDialog(const FFileDialogDesc& Desc);

/** Chooses a folder; Filters and DefaultName do not apply. The choice's Path is the folder. */
FFileDialogChoice ShowPickFolderDialog(const FFileDialogDesc& Desc);
