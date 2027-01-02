#pragma once

#include "Core/CoreTypes.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FThumbnails;

inline constexpr const char* ContentBrowserPanelName = "Content Browser";

/** What the user wants of a file. */
enum class EContentRequest : uint8
{
	/** To open it as the scene that is edited. */
	OpenScene,
	/** To open it in the window that edits files of its kind. */
	OpenAsset,
	/** To make it, and open it then. There is no file of that name yet. */
	Create,
};

struct FContentRequest
{
	EContentRequest Kind = EContentRequest::OpenScene;
	/** In the project. */
	std::string Path;
	/** For a new file that is a child of another one: that one. */
	std::string Parent;
};

/**
 * The project's files, a folder at a time, as tiles: images, models, prefabs and materials with their picture, others
 * with a page that says what they are. A click opens a folder, files can be dragged (EditorDragAsset), and double
 * clicking a scene file (*.scene.json) or one that has an editor of its own (HasEditor) asks to open it. Menus make new
 * ones. Files that come, go or change on disk do so in the panel about a second later.
 */
class FContentBrowser
{
public:
	explicit FContentBrowser(std::filesystem::path InRoot);

	/** Draws the panel, with pictures from Thumbnails if given. Returns what the user asked for. */
	std::optional<FContentRequest> Draw(FThumbnails* Thumbnails = nullptr);

	/** Whether files of this name are edited in a window of their own. */
	static bool HasEditor(std::string_view FileName);

	/** Asks for the name of a new file of the folder, whose own name ends with Suffix; the button makes it. */
	void AskForNewFile(std::string_view Suffix, std::string Parent = {});

	/** The folder shown, relative to the project root ("" for the root). */
	const std::string& GetFolder() const { return Folder; }

	/** Shows a folder (relative to the project root); false, changing nothing, if it is not a folder in the project. */
	bool OpenFolder(const std::string& RelativeFolder);

	/** The folder's entries as shown: folders first, then files, each sorted by name, whatever the case. */
	struct FEntry
	{
		std::string Name;
		bool bFolder = false;
		/** When it was last written. */
		std::filesystem::file_time_type Time;
	};
	const std::vector<FEntry>& GetEntries() const { return Entries; }

	/** Reads the folder again at once, or shows the closest one above it that is still there. */
	void Refresh();

private:
	/** The project relative path of an entry of the folder. */
	std::string GetPath(const std::string& Name) const;
	/** One entry, where ImGui's cursor is; true when it was clicked. */
	bool DrawTile(const FEntry& Entry, FThumbnails* Thumbnails);
	/** Asks for the name of NewFile. Returns the file once that is one that can be made. */
	std::optional<FContentRequest> DrawNewFilePopup();

	std::filesystem::path Root;
	std::string Folder;
	std::vector<FEntry> Entries;
	/** When the panel reads the folder again, in ImGui's time. */
	double NextRefreshTime = 0.0;

	/** A file that is to be made, while its name is asked for. */
	struct FNewFile
	{
		std::string Suffix;
		std::string Parent;
		/** Without the suffix. */
		std::string Name;
		std::string Error;
		bool bFocusName = false;
	};
	FNewFile NewFile;
	bool bOpenNewFile = false;
};
