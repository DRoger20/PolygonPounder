#pragma once

#include "Core/Json.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class FPrefabLibrary;
struct FPrefabBaseline;

/**
 * Maps runtime asset ids to stable references (normally project relative paths) while saving, and back while
 * loading. The renderer and the audio engine hand out the ids; an asset manager implements this interface.
 */
class IAssetResolver
{
public:
	virtual ~IAssetResolver() = default;

	/** Stable reference for an id, or an empty string if the asset has none (it is then saved as null). */
	virtual std::string GetAssetPath(EAssetType Type, uint32 Id) const = 0;

	/** Id for a reference, loading the asset if needed, or InvalidAssetId if it cannot be found or loaded. */
	virtual uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) = 0;

	/** Where the prefabs are that documents have instances of, or null if there are none. */
	virtual FPrefabLibrary* GetPrefabs() { return nullptr; }
};

/**
 * A single value as scene files write it, for other documents: assets as their paths, or their ids without Assets.
 * Entities are null, since only a scene's own document can name them.
 */
FJson SaveValue(const FDynamicValue& Value, IAssetResolver* Assets);

/**
 * Reads what SaveValue wrote into OutValue, which says by the type it holds what to expect. Returns an empty string,
 * or what is wrong, and then OutValue stays as it was: Json is something else, or an asset that cannot be found.
 */
std::string LoadValue(const FJson& Json, FDynamicValue& OutValue, IAssetResolver* Assets);

struct FSceneLoadResult
{
	/** False only when the document is not a usable scene at all; then Error says why and nothing was created. */
	bool bSuccess = false;
	std::string Error;
	/** Created entities that had no parent in the document, in document order. */
	std::vector<FEntity> Roots;
	/** Every created entity, in document order; of an instance of a prefab its own entity, and then its parts. */
	std::vector<FEntity> Entities;
	/** What the document calls each of Entities: its Id, or "5/1" for the part 1 of the instance 5. */
	std::vector<std::string> References;
	/** Problems that were skipped over (unknown components or properties, wrong values, unresolved assets...). */
	std::vector<std::string> Warnings;
};

/** What saving wrote. */
struct FSavedEntities
{
	/** The entities that are in the document, and what it calls each, as loading it gives them (FSceneLoadResult). */
	std::vector<FEntity> Entities;
	std::vector<std::string> References;
	/** The entity that each of the document's entries is for: those of Entities that are not parts of an instance. */
	std::vector<FEntity> Entries;
};

/** How to save entities, for what an editor does with prefabs. */
struct FSaveOptions
{
	/**
	 * The instance whose prefab is being written, rather than a scene: what is part of it is an entity of the document,
	 * and not a change.
	 */
	FEntity PrefabOf = NullEntity;
	/** The Ids of entities that have to keep one, in place of those that they have in the scene's document. */
	std::function<std::optional<int64>(FEntity Entity)> ChooseId;
	/** The first Id for the others, with ChooseId. */
	int64 NextId = 0;
	/** An instance that is written without its changes, and without what was added below it. */
	FEntity Reverted = NullEntity;
	/** An instance whose prefab is about to change, and what it is compared with in place of what the library has. */
	FEntity Changed = NullEntity;
	const FPrefabBaseline* ChangedBaseline = nullptr;
};

/**
 * Saves scenes, or parts of them, as JSON documents and loads them back using the reflected component types.
 *
 * Document layout (format "PolygonPounderScene", version 2):
 *
 *     { "Format": "PolygonPounderScene", "Version": 2, "Entities": [
 *         { "Id": 0, "Name": "Player", "Components": { "Transform": { "Position": [0, 1, 0] }, ... } },
 *         { "Id": 1, "Name": "Hat", "Parent": 0, "Components": { ... } } ] }
 *
 * Ids are only meaningful inside one document; they link children to parents and entity properties to their
 * targets. An entity keeps its Id as long as it is there (FDocumentIdComponent, AssignDocumentIds), and "NextId" says
 * from where on none was ever used, if that is more than one after the last. Entities are written parents first with
 * children in order, so loading reproduces the hierarchy and the order of children. Only entities created through
 * FScene (which have a hierarchy component) and only reflected components are saved. Transient properties are never
 * written.
 *
 * Property values: booleans, numbers, strings, [x, y(, z(, w))] arrays for vectors, [x, y, z, w] for quaternions,
 * entry names for enums, document ids (or null) for entities, and for assets either the resolver's reference
 * (or null) or, without a resolver, the raw runtime id, which is only meaningful within one run of the program.
 *
 * The Script component holds a list of scripts, each a class and the values of its fields:
 *
 *     "Script": { "Scripts": [ { "Class": "Game.Turret", "Fields": { ... } }, { "Class": "Game.Health" } ] }
 *
 * Script fields carry their own types, because the C# class that defines them is not known here. Each value is
 * written as a property of that type would be:
 *
 *     "Fields": { "Speed": { "Type": "Float", "Value": 2.5 }, "Target": { "Type": "Entity", "Value": 0 },
 *                 "Model": { "Type": "Asset", "AssetType": "Mesh", "Value": "builtin:Cube" } }
 *
 * Types are the EPropertyType names except Enum and Scripts. A malformed script or field is skipped with a warning.
 *
 * The Actor component lists C++ classes the same way: the entity's actor class (if one derives from AActor) and its
 * components (UActorComponent), with the values of their properties. Classes are named without their A or U:
 *
 *     "Actor": { "Classes": [ { "Class": "Door", "Fields": { "OpenAngle": { "Type": "Float", "Value": 90 } } } ] }
 *
 * An instance of a prefab, which is such a document with one entity at its root, is a single entry, with what differs
 * from the prefab and no more:
 *
 *     { "Id": 5, "Name": "Goblin", "Prefab": "Prefabs/Goblin.prefab.json",
 *       "Components": { "Transform": { "Position": [3, 0, 1] } }, "RemovedComponents": [ "AudioSource" ],
 *       "Parts": { "2": { "Name": ..., "Components": { ... }, "RemovedComponents": [ ... ], "Parent": ... } },
 *       "RemovedParts": [ "4" ] }
 *
 * Parts are named by their Ids in the prefab's document, and "3/1" is the part 1 of the instance 3 of another prefab
 * in it. Other entities of the document name them as "5/2", as a parent or in a property. Where it stands (Position and
 * Rotation) and its name are always the instance's own. Lists of scripts and classes only have changed fields, by
 * class, when the classes are the prefab's: "Scripts": { "Game.Health": { "Max": { "Type": "Float", "Value": 50 } } },
 * with null for a field that has no saved value any more.
 *
 * Prefabs come from the resolver's library (IAssetResolver::GetPrefabs). Without one, instances are saved as plain
 * entities. One whose prefab cannot be read is an empty entity, which is saved as it was loaded.
 *
 * Version 1 documents, whose Script component held one script ("Script": { "Class": ..., "Fields": ... }), load as
 * a list of that one script.
 *
 * Loading is forgiving, because documents are also written by hand and by AI agents: properties and components a
 * document leaves out keep their defaults, and unknown names or bad values are skipped with a warning rather than
 * failing the load. "Id" is optional for entities nothing refers to. Loading the same document several times
 * instantiates it several times, which is how prefabs are spawned.
 */
class FSceneSerializer
{
public:
	static constexpr const char* FormatName = "PolygonPounderScene";
	static constexpr int32 FormatVersion = 2;

	/** Turns an entity reference value into an entity; nullopt if the value is not a reference to one. */
	using FEntityReader = std::function<std::optional<FEntity>(const FJson& Value)>;
	/** Writes a reference to a (never null) entity. */
	using FEntityWriter = std::function<FJson(FEntity Entity)>;

	/** Assets may be null: asset ids are then saved and loaded as raw numbers. */
	explicit FSceneSerializer(const FTypeRegistry& InTypes, IAssetResolver* InAssets = nullptr);
	/** For raw asset ids, with InAssets null, in scenes that are linked to prefabs. */
	FSceneSerializer(const FTypeRegistry& InTypes, IAssetResolver* InAssets, FPrefabLibrary* InPrefabs);

	/** Every root entity of the scene (in creation order) with all of its descendants. */
	FJson SaveScene(const FScene& Scene, FSavedEntities* OutSaved = nullptr) const;

	/**
	 * The given entities with all of their descendants, as a prefab. Each listed entity becomes a root of the
	 * document; entities that are invalid, or already included as a descendant of another listed one, are skipped.
	 * Entity properties pointing outside the saved entities are written as null.
	 */
	FJson SaveEntities(const FScene& Scene,
					   std::span<const FEntity> Roots,
					   FSavedEntities* OutSaved = nullptr,
					   const FSaveOptions& Options = {}) const;

	/**
	 * Adds the document's entities to Scene. Its root entities are attached to Parent unless that is NullEntity. In a
	 * scene that has none before, they keep their Ids.
	 */
	FSceneLoadResult Load(FScene& Scene, const FJson& Document, FEntity Parent = NullEntity) const;

	/**
	 * Adds the document of the prefab Reference, as its instances are made. It fails, with nothing left in the scene,
	 * if the document has not exactly one entity at its root. bOutContainsItself says if it has an instance of
	 * Reference in it, however deep, which is not made.
	 */
	FSceneLoadResult
	LoadPrefab(FScene& Scene, const FJson& Document, std::string_view Reference, bool& bOutContainsItself) const;

	/** A document with a single instance of a prefab and nothing else. */
	static FJson MakeInstanceDocument(std::string_view Reference);

	/**
	 * What a part of an instance of a prefab, or the instance's own entity, changes, as the document has it:
	 * "Components" with the properties that differ and "RemovedComponents", each if there are any. Where the instance
	 * stands is no change. Empty for what is no part of an instance.
	 */
	FJson GetPrefabChanges(const FScene& Scene, FEntity Entity) const;

	/** Says in a document that no Id from NextId on was ever used, if its entities do not say so themselves. */
	static void SetNextId(FJson& Document, int64 NextId);

	/**
	 * One entity's components as a "Components" object of the document format, with entity references written by
	 * WriteEntity (null ones as null) instead of document ids. For tools that show or edit one entity at a time, such
	 * as the agent API. With bWithTransient it has the transient properties too, which documents and LoadComponents
	 * leave out.
	 */
	FJson SaveComponents(const FScene& Scene,
						 FEntity Entity,
						 const FEntityWriter& WriteEntity,
						 bool bWithTransient = false) const;

	/**
	 * Sets an existing entity's components from a "Components" object of the document format, adding those it lacks
	 * and leaving properties the object does not name alone, as Load does for the entities it creates. Entity
	 * reference values are read by ReadEntity. Returns the warnings (each starting with Where); like Load, nothing in
	 * the object is fatal.
	 */
	std::vector<std::string> LoadComponents(FScene& Scene,
											FEntity Entity,
											const FJson& Components,
											const FEntityReader& ReadEntity,
											const std::string& Where) const;

	/** SaveScene followed by SaveJsonFile, with "NextId" where the scene needs it. */
	bool SaveSceneToFile(const FScene& Scene, const std::filesystem::path& Path) const;

	/** LoadJsonFile followed by Load. Unreadable or unparsable files fail with the reason in Error. */
	FSceneLoadResult LoadFromFile(FScene& Scene, const std::filesystem::path& Path, FEntity Parent = NullEntity) const;

private:
	/** What the documents that one call loads have in common. */
	struct FLoading;

	FSceneLoadResult LoadDocument(FScene& Scene, const FJson& Document, FEntity Parent, FLoading& Loading) const;
	/** Adds an instance of a prefab. False, with nothing added, if it cannot be made. */
	bool LoadInstance(FScene& Scene,
					  const std::string& Reference,
					  FLoading& Loading,
					  FSceneLoadResult& OutResult,
					  std::string& OutError) const;

	const FTypeRegistry& Types;
	IAssetResolver* Assets;
	FPrefabLibrary* Prefabs;
};
