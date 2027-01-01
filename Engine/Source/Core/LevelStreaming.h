#pragma once

#include "Core/Entity.h"
#include "Core/System.h"

#include <string>
#include <unordered_map>
#include <vector>

class FAssetManager;
class FLevelLoader;
class FTypeRegistry;

/**
 * Adds the scenes that LevelStreaming components (FLevelStreamingComponent) name to the scene that plays, and removes
 * them again: a large world in pieces, of which only those near the camera are there. Files are read in the background,
 * and one piece is added in a frame at most, but for those that are there from the start, which the first frame waits
 * for.
 *
 * It also fills the progress bars of loading scenes (FProgressBarComponent::bShowsLoading).
 *
 * Add it before all systems that look at the scene. What it adds goes with the scene.
 */
class FLevelStreamingSystem final : public FSystem
{
public:
	FLevelStreamingSystem(const FTypeRegistry& InTypes, FAssetManager& InAssets, FLevelLoader& InLoader);

	void OnBeginFrame(FScene& Scene) override;

private:
	/** What was made of one component's scene. */
	struct FPiece
	{
		std::string Scene;
		/** What is directly below the component's entity. */
		std::vector<FEntity> Roots;
		bool bLoaded = false;
		/** It cannot be loaded, which was logged: not tried again. */
		bool bFailed = false;
	};

	bool AddPiece(FScene& Scene, FEntity Entity, FPiece& Piece);
	void RemovePiece(FScene& Scene, FEntity Entity, FPiece& Piece);

	const FTypeRegistry& Types;
	FAssetManager& Assets;
	FLevelLoader& Loader;
	std::unordered_map<FEntity, FPiece> Pieces;
	bool bFirstFrame = true;
};
