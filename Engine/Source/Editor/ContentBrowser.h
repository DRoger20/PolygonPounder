#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class FThumbnails;

inline constexpr const char* ContentBrowserPanelName = "Content Browser";

/**
 * The project's files, a folder at a time, as tiles: images, models and prefabs with their picture, others with a page
 * that says what they are. A click opens a folder, files can be dragged (EditorDragAsset), and double clicking a scene
 * file (*.scene.json) asks to open it. Files that come, go or change on disk do so in the panel about a second later.
 */
class FContentBrowser
{
public:
	explicit FContentBrowser(std::filesystem::path InRoot);

	/**
	 * Draws the panel, with pictures from Thumbnails if given. Returns a project file the user asked to open as a
	 * scene.
	 */
	std::optional<std::filesystem::path> Draw(FThumbnails* Thumbnails = nullptr);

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
	/** The project relative path of an entry. */
	std::string GetPath(const FEntry& Entry) const;
	/** One entry, where ImGui's cursor is; true when it was clicked. */
	bool DrawTile(const FEntry& Entry, FThumbnails* Thumbnails) const;

	std::filesystem::path Root;
	std::string Folder;
	std::vector<FEntry> Entries;
	/** When the panel reads the folder again, in ImGui's time. */
	double NextRefreshTime = 0.0;
};
