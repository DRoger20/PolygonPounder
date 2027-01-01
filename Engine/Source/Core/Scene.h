#pragma once

#include "Core/Components.h"
#include "Core/Registry.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/** What an entity's Transform is relative to. */
struct FTransformSpace
{
	/** The entity whose space it is in; null for the world. */
	FEntity Entity = NullEntity;
	/** The bone of that entity it is attached to (FBoneAttachmentComponent), from the bone's space to the entity's, or
	 * null. */
	const glm::mat4* Bone = nullptr;
};

/**
 * A scene is a registry plus the entity conventions every engine system relies on: each scene entity has a
 * name, a transform and a hierarchy component.
 */
class FScene
{
public:
	/** Creates an entity with Name, Transform and Hierarchy components. */
	FEntity CreateEntity(std::string Name = "Entity");

	/** Destroys the entity and, recursively, all of its children. */
	void DestroyEntity(FEntity Entity);

	/**
	 * Re-parents Child under NewParent (NullEntity detaches to the root). The local transform is preserved.
	 * Returns false, leaving the scene untouched, if either entity is invalid or the change would create a cycle.
	 */
	bool SetParent(FEntity Child, FEntity NewParent);

	FEntity GetParent(FEntity Entity) const;
	const std::vector<FEntity>& GetChildren(FEntity Entity) const;

	/** True if Ancestor is a strict ancestor of Entity. */
	bool IsAncestorOf(FEntity Ancestor, FEntity Entity) const;

	/** The entities without a parent, in the order they were created, which scene files and the Outliner have too. */
	std::vector<FEntity> GetRoots() const;

	/** Those of Entities that are below no other of them, each once, in the same order. Invalid ones are left out. */
	std::vector<FEntity> GetTopmost(std::span<const FEntity> Entities) const;

	/**
	 * Entities and all that is below them, each once: parents before their children, children in order. Invalid ones
	 * are left out.
	 */
	std::vector<FEntity> GetSubtrees(std::span<const FEntity> Entities) const;

	/** Transform of the entity in world space, composed through all of its ancestors and the bones it is attached to.
	 */
	glm::mat4 GetWorldMatrix(FEntity Entity) const;

	/**
	 * The space the entity's Transform is in, in the world: that of its parent, or of the bone it is attached to. Where
	 * an entity is to be at World, its Transform is inverse(GetParentMatrix(Entity)) * World.
	 */
	glm::mat4 GetParentMatrix(FEntity Entity) const;

	/** One step of the way GetWorldMatrix goes up from an entity. The bone's matrix is the pose's, which is replaced by
	 * the next. */
	FTransformSpace GetTransformSpace(FEntity Entity) const;

	/** The closest entity with an AnimationPlayer, from Entity itself upwards, or NullEntity. */
	FEntity FindAnimationPlayer(FEntity Entity) const;

	/** Returns an entity with the given name, or NullEntity. If names are not unique, which one is unspecified. */
	FEntity FindEntityByName(std::string_view Name) const;

	/**
	 * Chooses the camera the scene is seen and heard through, an entity with a Camera component, such as the player's
	 * (APlayerController's view target); NullEntity for the first one. It is not saved.
	 */
	void SetActiveCamera(FEntity Entity) { ActiveCamera = Entity; }
	FEntity GetActiveCamera() const { return ActiveCamera; }

	/** The active camera while it exists and has a Camera component, else the first entity with one, else none. */
	FEntity FindViewCamera() const;

	/** What FindViewCamera sees, or nothing without a camera. */
	std::optional<FCameraView> GetCameraView() const;

	/**
	 * The Id that the next entity without one gets in the scene's document (AssignDocumentIds). Ids are never used
	 * again: an instance's changes to a part that its prefab has no more must not go to another one.
	 */
	int64 GetNextDocumentId() const { return NextDocumentId; }
	void SetNextDocumentId(int64 Id) { NextDocumentId = Id; }

	FRegistry& GetRegistry() { return Registry; }

	const FRegistry& GetRegistry() const { return Registry; }

private:
	/** Moves a matrix from the space the entity's Transform is in to the world. */
	glm::mat4 ToWorld(FEntity Entity, glm::mat4 Matrix) const;

	FRegistry Registry;
	FEntity ActiveCamera = NullEntity;
	int64 NextDocumentId = 0;
};
