#pragma once

#include "Core/Entity.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include "Core/Json.h"

#include <deque>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/**
 * The document the editor works on: one scene, the file it came from, the selection, whether it has unsaved changes,
 * and the undo history. Every change the editor makes goes through a session function, so it is in one place to test,
 * to record for undo, and to drive from the AI agent control API later. Property values are edited in place by the
 * inspector, which calls MarkModified.
 *
 * Undo works on snapshots: after each recorded change the session keeps the scene as a document (saved with raw asset
 * ids, which stay valid for the whole run), and undoing loads the previous one into a new scene. So entity handles
 * change on undo and redo (the selection is carried over), and only what a scene file holds is restored: reflected
 * components, names and the hierarchy, not transient runtime state.
 *
 * Edits complete in one call (create, destroy, duplicate, instantiate, reparent, add or remove a component) are
 * recorded as an undo step at once. Edits that a gesture repeats frame after frame (SetWorldMatrix while dragging a
 * gizmo, RenameEntity while typing, MarkModified while dragging a number) stay uncommitted until Commit, which the
 * editor calls when the gesture ends, so the whole gesture is one step.
 */
class FEditorSession
{
public:
	/** Undo steps kept; older ones are forgotten. */
	static constexpr size_t MaxUndoSteps = 100;

	/** Types describes the components the editor shows; Assets (optional) resolves asset references in scene files. */
	explicit FEditorSession(const FTypeRegistry& InTypes, IAssetResolver* InAssets = nullptr);

	FScene& GetScene() { return *Scene; }
	const FScene& GetScene() const { return *Scene; }
	const FTypeRegistry& GetTypes() const { return Types; }
	IAssetResolver* GetAssets() const { return Assets; }

	// ---- Selection ----

	/**
	 * The entity that was selected last, or NullEntity: the one that the Details panel shows the values of. It is
	 * always a valid entity of the scene.
	 */
	FEntity GetSelection() const;

	/** All selected entities in the order they were selected, so that GetSelection is the last. */
	std::vector<FEntity> GetSelectedEntities() const;

	/**
	 * The selected entities that are below no other selected one, in the order the scene has them: what is moved,
	 * copied and deleted, since all below them goes with them.
	 */
	std::vector<FEntity> GetSelectedRoots() const;

	/** Of GetSelectedRoots, the one that GetSelection is or is below, or NullEntity: where the gizmo is. */
	FEntity GetSelectedRoot() const;

	bool IsSelected(FEntity Entity) const;

	/** Selects only this entity; NullEntity or an entity that is not valid clears the selection. */
	void Select(FEntity Entity);

	/** Selects these entities, the last of which GetSelection is then. Invalid and repeated ones are left out. */
	void SetSelection(std::span<const FEntity> Entities);

	/** Adds an entity to the selection, as the last, or takes it out if it is selected. */
	void ToggleSelected(FEntity Entity);

	/** Selects every entity of the scene. */
	void SelectAll();

	// ---- Edits ----

	/** Creates an entity (under Parent unless that is NullEntity or not valid) and selects it. */
	FEntity CreateEntity(std::string Name = "Entity", FEntity Parent = NullEntity);

	/** Destroys an entity and its descendants, which are not selected any more then. */
	void DestroyEntity(FEntity Entity);
	/** Destroys entities with their descendants, as one undo step. */
	void DestroyEntities(std::span<const FEntity> Entities);

	/**
	 * Copies an entity with its descendants and components next to it (under the same parent), and selects the copy.
	 * Entity references inside the copied subtree point into the copy. Returns NullEntity for an invalid entity.
	 */
	FEntity DuplicateEntity(FEntity Entity);
	/**
	 * Copies entities with their descendants, each next to the one it is a copy of, as one undo step, and selects the
	 * copies. References between them point to the copies. Returns those of the topmost entities, in the order the
	 * scene has the originals.
	 */
	std::vector<FEntity> DuplicateEntities(std::span<const FEntity> Entities);

	/**
	 * Puts entities under a new one named "Group", which it selects and returns, as one undo step. They stay where they
	 * are in the world, and the group stands at Position in it. It is below their parent if they have the same one,
	 * else at the root. Returns NullEntity if none of the entities is valid.
	 */
	FEntity GroupEntities(std::span<const FEntity> Entities, const glm::vec3& Position);

	/**
	 * True for an entity that only holds others together, as GroupEntities makes them: it has children and no component
	 * but the Transform.
	 */
	bool IsGroup(FEntity Entity) const;

	/**
	 * Takes the groups (IsGroup) among the entities apart, as one undo step: what is in one moves to its parent, where
	 * it stays in its place in the world and is selected, and the group is gone. False if there is none.
	 */
	bool UngroupEntities(std::span<const FEntity> Entities);

	/**
	 * Adds a copy of a prefab (or scene) document's entities under Parent (NullEntity: at the root) and selects its
	 * roots, the first as GetSelection, which it returns, as one undo step. Documents come from LoadPrefabDocument
	 * (Core/Prefab.h), which also makes them for model files. Returns NullEntity with OutError set, changing nothing,
	 * if it is not a scene document; warnings about its contents are returned either way.
	 */
	FEntity InstantiatePrefab(const FJson& Document,
							  FEntity Parent,
							  std::string& OutError,
							  std::vector<std::string>& OutWarnings);

	/**
	 * InstantiatePrefab with the document LoadPrefabDocument reads from File: a prefab or scene file, or a model file
	 * inside ProjectRoot. OutWarnings has the model import's warnings, then the document's.
	 */
	FEntity InstantiateFile(const std::filesystem::path& ProjectRoot,
							const std::filesystem::path& File,
							FEntity Parent,
							std::string& OutError,
							std::vector<std::string>& OutWarnings);

	/**
	 * An entity with its descendants as prefab text for the clipboard: a scene document (see FSceneSerializer) with
	 * asset references written as paths when the session has a resolver, so it pastes into other scenes and other
	 * editors. Empty for an invalid entity.
	 */
	std::string CopyEntity(FEntity Entity) const;
	/**
	 * The same for several entities, in the order the scene has them. Where their parents are not the same one, the
	 * places are written as seen from the parent of the last entity, next to which they are pasted: they keep their
	 * places next to each other.
	 */
	std::string CopyEntities(std::span<const FEntity> Entities) const;

	/**
	 * Writes an entity with its descendants to a prefab file, in a new folder if need be, for scenes and games to add
	 * copies of. The prefab stands at the origin, so that copies are where they are put: at the entity's own height, or
	 * without any offset if it is below another entity. The scene stays as it is, without a link to the file. False
	 * with OutError set if there is no such entity, while playing, for the scene's own file, or if it cannot be
	 * written.
	 */
	bool SavePrefab(FEntity Entity, const std::filesystem::path& Path, std::string& OutError) const;

	/**
	 * Adds the entities of prefab text (from CopyEntity, or written by hand) under Parent (NullEntity: at the root) and
	 * selects its roots, as InstantiatePrefab does, as one undo step. Returns NullEntity with OutError set, changing
	 * nothing, for text that is not a scene document; warnings about its contents are returned either way.
	 */
	FEntity Paste(std::string_view Text, FEntity Parent, std::string& OutError, std::vector<std::string>& OutWarnings);

	/**
	 * Moves an entity under another (NullEntity: to the root); false for a cycle. It keeps its local transform, or with
	 * bKeepWorldTransform its place in the world, but for the shear that no transform can hold.
	 */
	bool SetParent(FEntity Entity, FEntity NewParent, bool bKeepWorldTransform = false);
	/**
	 * Moves entities under another, as one undo step. Those that are the new parent itself or above it stay where they
	 * are, and so do those that are below others of the entities, with which they go. False if none was moved.
	 */
	bool SetParents(std::span<const FEntity> Entities, FEntity NewParent, bool bKeepWorldTransform = false);

	/**
	 * Moves an entity so its world transform becomes World, by setting its local transform under its parent (what the
	 * gizmo does). Shear that a non-uniformly scaled parent would need is dropped (see
	 * FTransformComponent::FromMatrix). False, changing nothing, if the entity is not valid or World is not a usable
	 * transform.
	 */
	bool SetWorldMatrix(FEntity Entity, const glm::mat4& World);

	/** Renames an entity (uncommitted, see Commit); false if it is not valid. */
	bool RenameEntity(FEntity Entity, std::string Name);

	/** Adds a default component of the type unless the entity already has one; false if it is not valid. */
	bool AddComponent(FEntity Entity, const FComponentTypeInfo& Type);

	/** Removes a component; false if the entity is not valid or the type is the Transform, which every entity keeps. */
	bool RemoveComponent(FEntity Entity, const FComponentTypeInfo& Type);

	/**
	 * Records that the scene changed in a way the session did not do itself (the inspector editing a property in
	 * place). The change is uncommitted; Description names the undo step if it is the first change since the last
	 * commit.
	 */
	void MarkModified(std::string_view Description = "Edit");

	/** True when the scene differs from its file (or, never saved, from the empty scene it started as). */
	bool IsModified() const;

	// ---- Undo ----

	/**
	 * Records the uncommitted changes as one undo step, named after the first of them. Nothing is recorded if the
	 * scene ended up as it was (a value dragged away and back).
	 */
	void Commit();

	/**
	 * Makes every edit until the matching EndEditGroup one undo step named Description, such as a command of the agent
	 * API that creates an entity and sets its components. Groups nest (the outermost one names the step). Inside a
	 * group nothing is committed, and Undo and Redo refuse.
	 */
	void BeginEditGroup(std::string_view Description);
	void EndEditGroup();

	bool HasUncommittedChanges() const { return bUncommitted; }

	/** True if there is something to undo (uncommitted changes count: Undo commits them first). */
	bool CanUndo() const { return !bPlaying && (bUncommitted || !UndoStack.empty()); }
	bool CanRedo() const { return !bPlaying && !RedoStack.empty(); }

	/** What Undo and Redo would change ("Create Entity"), or an empty string if there is nothing. */
	std::string GetUndoDescription() const;
	std::string GetRedoDescription() const;

	/** Returns the scene (and the selection) to before the last step; false if there is none. */
	bool Undo();

	/** Applies the last undone step again; false if there is none. Any new step clears what can be redone. */
	bool Redo();

	// ---- Play mode ----

	/**
	 * Starts playing the scene: systems may change it freely from now on, but nothing is recorded for undo, undo and
	 * redo are unavailable, and the scene cannot be saved; EndPlay brings it back. Uncommitted changes are committed
	 * first. The session's edit functions still work (their changes are discarded with the rest). False if playing.
	 */
	bool BeginPlay();

	/**
	 * Returns the scene to how it was when BeginPlay was called (entity handles change, as with undo). The selection
	 * stays on the same entities if they existed before playing, is cleared if it was cleared, and otherwise (entities
	 * created while playing, or in another scene) goes back to the selection from before. False if not playing.
	 */
	bool EndPlay();

	/**
	 * While playing: puts another scene in place of the one that plays, as a game does that opens a level, and selects
	 * nothing. EndPlay still brings back the scene that is edited.
	 */
	void ReplacePlayScene(std::unique_ptr<FScene> Next);

	/**
	 * While playing: puts the edited scene, as it was when BeginPlay was called, in place of the one that plays. The
	 * selection stays on the same entity, as with EndPlay.
	 */
	void RestartPlayScene();

	/** True while a scene plays that is not the edited one (ReplacePlayScene). */
	bool IsPlayingOtherScene() const { return bPlayingOtherScene; }

	bool IsPlaying() const { return bPlaying; }

	// ---- Files ----

	/** Replaces the scene with an empty one that has no file, and forgets the undo history (and ends play mode). */
	void NewScene();

	/**
	 * Replaces the scene with the one in a scene file, forgets the undo history and ends play mode. On failure the
	 * current scene (and its history) stays and OutError says why. Warnings about the file's contents (see
	 * FSceneSerializer) are returned either way.
	 */
	bool OpenScene(const std::filesystem::path& Path, std::string& OutError, std::vector<std::string>& OutWarnings);

	/** Saves to the scene's file (committing what is uncommitted); false if it has none or writing fails. */
	bool SaveScene();

	/** Saves to Path, which becomes the scene's file; false while playing. */
	bool SaveSceneAs(const std::filesystem::path& Path);

	/** The scene's file, or an empty path for a scene never saved. */
	const std::filesystem::path& GetScenePath() const { return ScenePath; }

private:
	/** The scene at one point of its history. */
	struct FSnapshot
	{
		FJson Document;
		/** Document indices of the selected entities, in the order of FEditorSession::Selection. */
		std::vector<size_t> Selection;
		/** Live entities in document order; only kept up to date for the current state. */
		std::vector<FEntity> Entities;
		/** Tells states apart, to know whether the current one is the saved one. */
		uint64 Version = 0;
		/** The change that led to this state. */
		std::string Description;
	};

	FSnapshot TakeSnapshot() const;
	/** Rebuilds the scene and the selection from Current. */
	void RestoreCurrent();
	/** While playing the edited scene: keeps what is selected in it for when it comes back. */
	void KeepPlaySelection();
	/** Starts the history over from the scene as it is. */
	void ResetHistory();
	/** Before a change complete in one call: commits what is pending and notes the selection to come back to. */
	void BeginEdit();
	/** Records the change just made as one undo step. */
	void Record(std::string_view Description);
	/** Loads a document's entities under Parent and selects the roots, as one undo step named Description. */
	FEntity AddDocument(const FJson& Document,
						FEntity Parent,
						const char* Description,
						std::string& OutError,
						std::vector<std::string>& OutWarnings);
	/** Where Entities, the scene's in document order, have the selected ones. */
	std::vector<size_t> FindSelection(const std::vector<FEntity>& Entities) const;
	/** Moves an entity under a parent, keeping its place in the world if asked to, without recording it. */
	bool MoveToParent(FEntity Entity, FEntity NewParent, bool bKeepWorldTransform);

	const FTypeRegistry& Types;
	IAssetResolver* Assets = nullptr;
	std::unique_ptr<FScene> Scene;
	/** In the order they were selected. Some may be gone from the scene. */
	std::vector<FEntity> Selection;
	std::filesystem::path ScenePath;

	FSnapshot Current;
	std::deque<FSnapshot> UndoStack;
	std::vector<FSnapshot> RedoStack;
	uint64 NextVersion = 1;
	uint64 SavedVersion = 0;
	bool bUncommitted = false;
	bool bPlaying = false;
	bool bPlayingOtherScene = false;
	int32 EditGroupDepth = 0;
	std::string EditGroupDescription;
	std::string PendingDescription;
};
