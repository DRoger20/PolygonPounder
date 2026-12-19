#pragma once

#include "Core/Components.h"
#include "Core/Registry.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

	/** Transform of the entity in world space, composed through all of its ancestors. */
	glm::mat4 GetWorldMatrix(FEntity Entity) const;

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

	FRegistry& GetRegistry() { return Registry; }

	const FRegistry& GetRegistry() const { return Registry; }

private:
	FRegistry Registry;
	FEntity ActiveCamera = NullEntity;
};
