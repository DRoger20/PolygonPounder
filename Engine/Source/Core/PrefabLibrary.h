#pragma once

#include "Core/Json.h"
#include "Core/Scene.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class FTypeRegistry;
class IAssetResolver;

/** What an entity is in one instance of a prefab. */
struct FPrefabLink
{
	/** The entity at the top of the instance. */
	FEntity Instance = NullEntity;
	/**
	 * What the prefab's document calls it: its Id, or "3/1" for the entity 1 of another prefab, of which the document
	 * has an instance as its entity 3. Empty for the instance's own entity.
	 */
	std::string Part;
	/** The instance's own entity only: the prefab, as a path in the project. */
	std::string Prefab;
};

/**
 * On every entity of a scene that came from a prefab and is linked to it: scene files only have what differs from the
 * prefab, so that a change of the prefab reaches all its instances (see FSceneSerializer). Like names and the
 * hierarchy it is no component that the inspector or scene files show. Games have no use for it.
 */
struct FPrefabLinksComponent
{
	/**
	 * From the outermost instance that the entity is a part of to the innermost: prefabs may have instances of other
	 * prefabs in them, and may be one themselves, with changes, as a variant of it.
	 */
	std::vector<FPrefabLink> Links;
	/**
	 * For an instance whose prefab could not be read: its entry in the scene's document, which saving writes again, so
	 * that nothing is lost until the prefab is back.
	 */
	std::optional<FJson> Kept;
};

/** The Id that the scene's document has for an entity, which stays the same as long as the entity is there. */
struct FDocumentIdComponent
{
	int64 Id = 0;
};

/** The entity at the top of the outermost instance of a prefab that Entity is a part of, or itself is; null if none. */
FEntity FindPrefabInstance(const FScene& Scene, FEntity Entity);

/** The prefab of FindPrefabInstance, as a path in the project, or an empty string. */
std::string GetPrefabOf(const FScene& Scene, FEntity Entity);

/**
 * Makes an instance (see FindPrefabInstance) plain entities, as they are now. Instances of other prefabs that the
 * prefab had in it are instances of their own then. False if Instance is none.
 */
bool BreakPrefabLink(FScene& Scene, FEntity Instance);

/** Gives an Id to each entity of a scene that is going to be one in its document and has none yet. */
void AssignDocumentIds(FScene& Scene);

/** What a prefab makes without any changes: what its instances are compared with when they are saved. */
struct FPrefabBaseline
{
	FScene Scene;
	FEntity Root;
	/** What the prefab's document calls its Root, for entities that refer to it from inside. */
	int64 RootId = 0;
	/** An Id that the prefab's document never had. */
	int64 NextId = 0;
	/** What an instance is made of besides the root, in the order of loading, and what each is as an FPrefabLink::Part.
	 */
	std::vector<FEntity> Entities;
	std::vector<std::string> Parts;
	std::unordered_map<std::string, FEntity> EntityByPart;
	std::unordered_map<FEntity, std::string> PartByEntity;
	/** It has an instance of itself in it, however deep, which could not be made. No document should be written so. */
	bool bContainsItself = false;
};

/**
 * The prefab files of a project that its scenes have instances of. Each is read once, and stays as it was read until
 * Refresh: an open scene's instances are saved as what differs from the prefab that they were made from, so they have
 * to be saved before, and loaded again after the prefab has changed (FEditorSession::RefreshPrefabs).
 *
 * FAssetManager has one. Not for several threads at once.
 */
class FPrefabLibrary
{
public:
	/** InAssets finds what prefabs refer to, for baselines. It outlives the library. */
	FPrefabLibrary(std::filesystem::path InProjectRoot, IAssetResolver& InAssets);
	FPrefabLibrary(const FPrefabLibrary&) = delete;
	FPrefabLibrary& operator=(const FPrefabLibrary&) = delete;

	const std::filesystem::path& GetProjectRoot() const { return ProjectRoot; }
	IAssetResolver& GetAssets() const { return Assets; }

	/** What scenes call a prefab file, or nothing if it is not inside the project. */
	std::optional<std::string> GetReference(const std::filesystem::path& File) const;

	/** A prefab's document, which stays where it is until Refresh, or null with what is wrong in OutError. */
	const FJson* FindDocument(std::string_view Reference, std::string& OutError);

	/** A prefab as it is made without changes, or null if it cannot be read or is none (see MakeBaseline). */
	const FPrefabBaseline* FindBaseline(std::string_view Reference, const FTypeRegistry& Types);

	/**
	 * Makes what instances of a document are compared with. Null with OutError set if the document is no scene or has
	 * not exactly one entity at its root. Reference is its own file.
	 */
	std::unique_ptr<FPrefabBaseline>
	MakeBaseline(const FJson& Document, std::string_view Reference, const FTypeRegistry& Types, std::string& OutError);

	/** True if the file of a prefab that was read is another one now, or there is one that could not be read before. */
	bool HaveFilesChanged() const;

	/** Reads what has changed. What is no prefab any more stays as it was, so that open scenes lose nothing. */
	void Refresh(const FTypeRegistry& Types);

	/** Takes a document for a prefab that has just been written to its file. */
	void Set(std::string_view Reference, FJson Document);

	/**
	 * Takes the documents that another library of the same project has read, such as on another thread. Those that this
	 * one has read itself stay.
	 */
	void Adopt(FPrefabLibrary&& Other);

private:
	struct FPrefab
	{
		FJson Document;
		std::filesystem::file_time_type Time;
		/** Made when it is needed. */
		std::unique_ptr<FPrefabBaseline> Baseline;
		/** What Baseline was made with, also if it is null because none can be made; null before. */
		const FTypeRegistry* BaselineTypes = nullptr;
	};

	std::filesystem::path GetFile(const std::string& Reference) const;
	/** Prefabs have others in them, so none of the baselines can be trusted after a change. */
	void ForgetBaselines();

	std::filesystem::path ProjectRoot;
	IAssetResolver& Assets;
	/** By FAssetManager::NormalizeReference. */
	std::map<std::string, FPrefab, std::less<>> Prefabs;
	/** Those that could not be read, with the times of their files. */
	std::map<std::string, std::filesystem::file_time_type, std::less<>> Unread;
};
