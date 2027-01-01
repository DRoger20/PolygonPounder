#pragma once

#include "Core/Components.h"
#include "Core/Landscape.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

class FAssetManager;
class FScene;

/** Gives the landscape with an id, or null. */
using FLandscapeSource = std::function<std::shared_ptr<const FLandscape>(FLandscapeId Id)>;

/**
 * The landscapes of a game by their ids (EAssetType::Landscape), for all who need the ground: the renderer, physics,
 * navigation and the game's code. An editor puts a changed landscape in the place of the one before; the id stays, and
 * whoever made something from the old one sees that it is another.
 */
class FLandscapeLibrary
{
public:
	FLandscapeId Add(std::shared_ptr<const FLandscape> Landscape);
	/** Null for an id that is none. */
	std::shared_ptr<const FLandscape> Find(FLandscapeId Id) const;
	void Replace(FLandscapeId Id, std::shared_ptr<const FLandscape> Landscape);

	/** Find, for those who do not know of libraries. The library has to outlive it. */
	FLandscapeSource GetSource() const;

	/** Whether a landscape is another one than in its file, which MarkSaved says. One that was added is as in it. */
	bool IsModified(FLandscapeId Id) const;
	void MarkSaved(FLandscapeId Id);
	/** Those that are modified. */
	std::vector<FLandscapeId> GetModified() const;
	/** Takes back all that was not saved. */
	void RevertModified();

private:
	struct FEntry
	{
		std::shared_ptr<const FLandscape> Current;
		std::shared_ptr<const FLandscape> Saved;
	};

	std::vector<FEntry> Entries;
};

/**
 * A landscape as a file (.landscape): numbers as they are in memory, little-endian, without what can be made from them,
 * and a tile of one height or one layer as one number.
 */
std::vector<uint8> WriteLandscape(const FLandscape& Landscape);
/** Null, with what is wrong in OutError, for bytes that are no landscape. */
std::shared_ptr<const FLandscape> ReadLandscape(std::span<const uint8> Bytes, std::string& OutError);

/** Writes the file beside the old one first, so that a crash leaves one of them. False if it cannot be written. */
bool SaveLandscapeToFile(const FLandscape& Landscape, const std::filesystem::path& File);

/**
 * Lets an asset manager load landscape files into a library, which outlives its use of it, and registers
 * builtin:Landscape: flat ground, 512 m along each side.
 */
void RegisterLandscapeAssets(FAssetManager& Assets, FLandscapeLibrary& Library);

/** The height of the ground below or above a place in the world, in the world too. Nothing without a landscape there,
 * and the highest where there are several. Landscapes that are tilted are left out. */
std::optional<float>
FindLandscapeHeight(const FScene& Scene, const FLandscapeLibrary& Library, const glm::vec3& Location);
