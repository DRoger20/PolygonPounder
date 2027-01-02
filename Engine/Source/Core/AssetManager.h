#pragma once

#include "Core/PrefabLibrary.h"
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
 * Gives what was read from a file to the system that owns it, on the thread that the asset manager is used on, and
 * returns its id, or InvalidAssetId on failure (after logging why).
 */
using FAssetFinisher = std::function<uint32()>;

/**
 * Reads a file for one asset type and does all the work that needs no other system, such as decoding it. Called from
 * any thread, several at once. Empty on failure (after logging why).
 */
using FAssetReader = std::function<FAssetFinisher(const std::filesystem::path& File)>;

/** The same for one part of a file (FAssetPartLoader). */
using FAssetPartReader = std::function<FAssetFinisher(const std::filesystem::path& File, std::string_view Part)>;

/** An asset and how scenes name it. */
struct FAssetKey
{
	EAssetType Type = EAssetType::Mesh;
	std::string Reference;

	auto operator<=>(const FAssetKey&) const = default;
};

/**
 * The assets that the one in a file is made of, such as the textures of a material. Called from any thread, several at
 * once.
 */
using FAssetNeedLister = std::function<std::vector<FAssetKey>(const std::filesystem::path& File)>;

/** The names of all the parts a file has for an FAssetPartLoader; none if it is no such file. */
using FAssetPartLister = std::function<std::vector<std::string>(const std::filesystem::path& File)>;

/**
 * Maps asset references to runtime ids and back, loading each referenced file at most once. A reference is either
 * a path relative to the project root ("Textures/Wood.png", always written with forward slashes) or a name
 * registered by code for an asset that has no file ("builtin:Cube"). A path may end in "#" and the name of a part of
 * the file, for files that hold several assets: "Models/Ship.fbx#Hull" is the Hull mesh of a model. The part is
 * everything after the first "#", taken as it is, so file names cannot contain "#".
 *
 * The asset manager is the IAssetResolver that makes saved scenes portable: hand it to FSceneSerializer. Loaders
 * for each asset type are installed by the modules that own them (RegisterRendererAssets, RegisterAudioAssets,
 * RegisterAnimationAssets), so this class depends on neither graphics nor audio.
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

	/**
	 * Installs (or replaces) the loader for parts of files, and what lists them for ListParts. Without a loader,
	 * references to parts fail.
	 */
	void SetPartLoader(EAssetType Type, FAssetPartLoader Loader, FAssetPartLister Lister = {});

	/**
	 * Installs (or replaces) the loader for one asset type's files as the two halves of its work, so that files can be
	 * read on other threads (FLevelLoader). Load does one after the other.
	 */
	void SetReader(EAssetType Type, FAssetReader Reader);
	/** The same for parts of files; see SetPartLoader. */
	void SetPartReader(EAssetType Type, FAssetPartReader Reader, FAssetPartLister Lister = {});

	/**
	 * Installs (or replaces) what says which other assets one of this type is made of. Whoever loads in the background
	 * loads those first, so that the finisher finds them.
	 */
	void SetNeedLister(EAssetType Type, FAssetNeedLister Lister);
	/** What reads the needs of a reference, for any thread to call; empty if its type has none. */
	std::function<std::vector<FAssetKey>()> MakeNeedsTask(EAssetType Type, std::string_view Reference) const;

	bool HasLoader(EAssetType Type) const;

	/**
	 * What reads the file of a reference, for any thread to call, and then returns what Finish takes. Empty if there
	 * is nothing to read: the asset is there, the reference is not allowed, or its type has no reader. It can outlive
	 * the asset manager, but not the systems that the readers belong to.
	 */
	std::function<FAssetFinisher()> MakeReadTask(EAssetType Type, std::string_view Reference) const;

	/**
	 * Takes an asset that was read and returns its id, as Load does. InvalidAssetId, without a word, if Finisher is
	 * empty: whoever needs the asset finds out with Load.
	 */
	uint32 Finish(EAssetType Type, std::string_view Reference, const FAssetFinisher& Finisher);

	/** True if files can have parts that are assets of this type, and ListParts knows them. */
	bool CanListParts(EAssetType Type) const { return static_cast<bool>(GetTable(Type).PartLister); }

	/**
	 * References to all the parts of this type in a file, which Reference names, with or without a part of it: the
	 * animations of a model, for example, for a user to choose from. Reads the file, but loads nothing.
	 */
	std::vector<std::string> ListParts(EAssetType Type, std::string_view Reference) const;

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

	/** All loaded and registered assets of a type, by their references. */
	const std::map<std::string, uint32, std::less<>>& GetAssets(EAssetType Type) const
	{
		return GetTable(Type).IdsByReference;
	}

	/** Number of loaded and registered assets of a type. */
	uint32 GetNumAssets(EAssetType Type) const;

	/**
	 * The canonical form of a project relative path: forward slashes, no "." or empty segments, and the part (after
	 * "#") as it was. Returns nullopt for empty references, empty parts, and anything that could point outside the
	 * project.
	 */
	static std::optional<std::string> NormalizeReference(std::string_view Reference);

	FPrefabLibrary* GetPrefabs() override { return &Prefabs; }
	const FPrefabLibrary& GetPrefabs() const { return Prefabs; }
	std::string GetAssetPath(EAssetType Type, uint32 Id) const override;
	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override { return Load(Type, Path); }

private:
	struct FTypeTable
	{
		FAssetLoader Loader;
		FAssetPartLoader PartLoader;
		FAssetPartLister PartLister;
		/** Empty for loaders that come in one piece. */
		FAssetReader Reader;
		FAssetPartReader PartReader;
		FAssetNeedLister NeedLister;
		std::map<std::string, uint32, std::less<>> IdsByReference;
		std::unordered_map<uint32, std::string> ReferencesById;
	};

	FTypeTable& GetTable(EAssetType Type) { return Tables[static_cast<size_t>(Type)]; }
	const FTypeTable& GetTable(EAssetType Type) const { return Tables[static_cast<size_t>(Type)]; }

	/** The file and the part, or an empty one, that a normalised reference is about. */
	std::pair<std::filesystem::path, std::string_view> FindFile(const std::string& Normalized) const;

	std::filesystem::path ProjectRoot;
	FTypeTable Tables[NumAssetTypes];
	FPrefabLibrary Prefabs;
};
