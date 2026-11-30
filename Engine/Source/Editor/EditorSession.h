#pragma once

#include "Core/Entity.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

/**
 * The document the editor works on: one scene, the file it came from, the selection and whether it has unsaved
 * changes. Every change the editor makes goes through a session function, so it is in one place to test, and in one
 * place to record for undo and to drive from the AI agent control API later. Property values are edited in place by
 * the inspector, which calls MarkModified.
 */
class FEditorSession
{
public:
	/** Types describes the components the editor shows; Assets (optional) resolves asset references in scene files. */
	explicit FEditorSession(const FTypeRegistry& InTypes, IAssetResolver* InAssets = nullptr);

	FScene& GetScene() { return *Scene; }
	const FScene& GetScene() const { return *Scene; }
	const FTypeRegistry& GetTypes() const { return Types; }
	IAssetResolver* GetAssets() const { return Assets; }

	// ---- Selection ----

	/** The selected entity, or NullEntity. It is always a valid entity of the scene. */
	FEntity GetSelection() const;

	/** Selects an entity; NullEntity or an entity that is not valid clears the selection. */
	void Select(FEntity Entity);

	// ---- Edits (each marks the scene modified) ----

	/** Creates an entity (under Parent unless that is NullEntity or not valid) and selects it. */
	FEntity CreateEntity(std::string Name = "Entity", FEntity Parent = NullEntity);

	/** Destroys an entity and its descendants; the selection is cleared if it was among them. */
	void DestroyEntity(FEntity Entity);

	/**
	 * Copies an entity with its descendants and components next to it (under the same parent), and selects the copy.
	 * Entity references inside the copied subtree point into the copy. Returns NullEntity for an invalid entity.
	 */
	FEntity DuplicateEntity(FEntity Entity);

	/**
	 * Adds a copy of a prefab (or scene) file's entities under Parent (NullEntity: at the root) and selects its first
	 * root. Returns NullEntity with OutError set if the file cannot be loaded; warnings are returned either way.
	 */
	FEntity InstantiatePrefab(const std::filesystem::path& File,
							  FEntity Parent,
							  std::string& OutError,
							  std::vector<std::string>& OutWarnings);

	/** Moves an entity under another (NullEntity: to the root), keeping its local transform; false for a cycle. */
	bool SetParent(FEntity Entity, FEntity NewParent);

	/**
	 * Moves an entity so its world transform becomes World, by setting its local transform under its parent (what the
	 * gizmo does). Shear that a non-uniformly scaled parent would need is dropped (see
	 * FTransformComponent::FromMatrix). False, changing nothing, if the entity is not valid or World is not a usable
	 * transform.
	 */
	bool SetWorldMatrix(FEntity Entity, const glm::mat4& World);

	/** Renames an entity; false if it is not valid. */
	bool RenameEntity(FEntity Entity, std::string Name);

	/** Adds a default component of the type unless the entity already has one; false if it is not valid. */
	bool AddComponent(FEntity Entity, const FComponentTypeInfo& Type);

	/** Removes a component; false if the entity is not valid or the type is the Transform, which every entity keeps. */
	bool RemoveComponent(FEntity Entity, const FComponentTypeInfo& Type);

	/** Records that the scene changed in a way the session did not do itself (the inspector editing a property). */
	void MarkModified() { bModified = true; }

	bool IsModified() const { return bModified; }

	// ---- Files ----

	/** Replaces the scene with an empty one that has no file. */
	void NewScene();

	/**
	 * Replaces the scene with the one in a scene file. On failure the current scene stays and OutError says why.
	 * Warnings about the file's contents (see FSceneSerializer) are returned either way.
	 */
	bool OpenScene(const std::filesystem::path& Path, std::string& OutError, std::vector<std::string>& OutWarnings);

	/** Saves to the scene's file; false if it has none (use SaveSceneAs) or writing fails. */
	bool SaveScene();

	/** Saves to Path, which becomes the scene's file. */
	bool SaveSceneAs(const std::filesystem::path& Path);

	/** The scene's file, or an empty path for a scene never saved. */
	const std::filesystem::path& GetScenePath() const { return ScenePath; }

private:
	const FTypeRegistry& Types;
	IAssetResolver* Assets = nullptr;
	std::unique_ptr<FScene> Scene;
	FEntity Selection = NullEntity;
	std::filesystem::path ScenePath;
	bool bModified = false;
};
