#pragma once

#include "Core/AssetManager.h"
#include "Editor/EditorSession.h"
#include "Editor/LandscapeEditing.h"

#include <filesystem>
#include <memory>
#include <string>

inline constexpr const char* LandscapePanelName = "Landscape";

/**
 * Ground like the one given, or of another size, with the heights of a picture (ImportLandscapeHeights): a PNG, or the
 * numbers of an .r16 file. Null with OutError set if it is neither.
 */
std::shared_ptr<const FLandscape> ReadHeightmap(const FLandscape& Ground,
												const std::filesystem::path& File,
												float MinHeight,
												float MaxHeight,
												std::string& OutError);

/**
 * The Landscape panel, after Unreal's landscape mode: the tools that change the ground with the mouse in the viewport
 * (FLandscapeSculptor), how large and how strong they are, and which layer is painted; and making new ground, or giving
 * it the heights of a picture. The tools work as long as the panel shows.
 */
class FLandscapePanel
{
public:
	void Draw(FEditorSession& Session, FAssetManager& Assets, FLandscapeSculptor& Sculptor);

private:
	void DrawTools(const FEditorSession& Session, FEntity Ground, FLandscapeSculptor& Sculptor);
	void DrawLayers(const FEditorSession& Session, FEntity Ground, FLandscapeSculptor& Sculptor);
	void DrawImport(FEditorSession& Session, FAssetManager& Assets, FEntity Ground);
	void DrawNew(FEditorSession& Session, FAssetManager& Assets);

	/** What new ground is like. */
	FLandscapeSize NewSize;
	/** A picture in the project, and the heights of black and white. */
	std::string Heightmap;
	float MinHeight = 0.0f;
	float MaxHeight = 100.0f;
	/** Why the last thing did not work. */
	std::string Error;
};
