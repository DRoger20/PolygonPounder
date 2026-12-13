#pragma once

#include "Core/SceneSerializer.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

/**
 * Loads a file for one asset type and returns the runtime id the owning system handed out (renderer, audio engine),
 * or InvalidAssetId on failure (after logging why).
 */
using FAssetLoader = std::function<uint32(const std::filesystem::path& File)>;

/**
 * Loads one part of a file, such as one mesh of a model ("Hull" in "Models/Ship.fbx#Hull") or an image inside it
 * ("Wood.png" in "Models/Ship.fbx#Wood.png"); see FAssetLoader.
 */
using FAssetPartLoader = std::function<uint32(const std::filesystem::path& File, std::string_view Part)>;

/**
 * Maps asset references to runtime ids and back, loading each referenced file at most once. A reference is either
 * a path relative to the project root ("Textures/Wood.png", always written with forward slashes) or a name
 * registered by code for an asset that has no file ("builtin:Cube"). A path may end in "#" and the name of a part of
 * the file, for files that hold several assets: "Models/Ship.fbx#Hull" is the Hull mesh of a model. The part is
 * everything after the first "#", taken as it is, so file names cannot contain "#".
 *
 * The asset manager is the IAssetResolver that makes saved scenes portable: hand it to FSceneSerializer. Loaders
 * for each asset type are installed by the modules that own them (RegisterRendererAssets, RegisterAudioAssets), so
 * Core stays independent of graphics and audio.
 *
 * Paths that would leave the project (absolute paths, drive letters, "..") are refused: scene files may come from
 * anywhere, including AI agents, and must not read arbitrary files.
 */
class FAssetManager final : public IAssetResolver
{
public:
	explicit FAssetManager(std::filesystem::path InProjectRoot);

	const std::filesystem::path& GetProjectRoot() const { return ProjectRoot; }

	/** Installs (or replaces) the loader for one asset type's files. */
	void SetLoader(EAssetType Type, FAssetLoader Loader);

	/** Installs (or replaces) the loader for parts of files; without one, references to parts fail. */
	void SetPartLoader(EAssetType Type, FAssetPartLoader Loader);

	bool HasLoader(EAssetType Type) const;

	/**
	 * Gives an asset created in code a reference, so scenes can save and load it. Returns false, changing nothing,
	 * if the reference is empty or already names a different asset, or the id is invalid or already registered
	 * under another reference.
	 */
	bool Register(EAssetType Type, std::string Reference, uint32 Id);

	/**
	 * Id for a reference, loading the file on first use. Returns InvalidAssetId (after logging) if the reference is
	 * not allowed, there is no loader for the type, or loading fails; failures are not remembered, so a later call
	 * tries again.
	 */
	uint32 Load(EAssetType Type, std::string_view Reference);

	/** Id for a reference that is already loaded or registered, without loading anything. */
	uint32 Find(EAssetType Type, std::string_view Reference) const;

	/** Number of loaded and registered assets of a type. */
	uint32 GetNumAssets(EAssetType Type) const;

	/**
	 * The canonical form of a project relative path: forward slashes, no "." or empty segments, and the part (after
	 * "#") as it was. Returns nullopt for empty references, empty parts, and anything that could point outside the
	 * project.
	 */
	static std::optional<std::string> NormalizeReference(std::string_view Reference);

	std::string GetAssetPath(EAssetType Type, uint32 Id) const override;
	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override { return Load(Type, Path); }

private:
	struct FTypeTable
	{
		FAssetLoader Loader;
		FAssetPartLoader PartLoader;
		std::map<std::string, uint32, std::less<>> IdsByReference;
		std::unordered_map<uint32, std::string> ReferencesById;
	};

	FTypeTable& GetTable(EAssetType Type) { return Tables[static_cast<size_t>(Type)]; }
	const FTypeTable& GetTable(EAssetType Type) const { return Tables[static_cast<size_t>(Type)]; }

	std::filesystem::path ProjectRoot;
	FTypeTable Tables[static_cast<size_t>(EAssetType::Sound) + 1];
};
