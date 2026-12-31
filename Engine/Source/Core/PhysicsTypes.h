#pragma once

#include "Core/Components.h"
#include "Core/CoreTypes.h"
#include "Core/Entity.h"

#include <glm/glm.hpp>

#include <functional>
#include <vector>

class FScene;

struct FRaycastHit
{
	FEntity Entity;
	glm::vec3 Position{0.0f};
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
	float Distance = 0.0f;
};

enum class ECollisionEventType : uint8
{
	/** Two bodies started touching (or a body entered a trigger). */
	Begin,
	/** Two bodies stopped touching (or a body left a trigger). */
	End,
};

/**
 * Two entities that started or stopped touching, wherever: sliding along a mesh from triangle to triangle is none, and
 * bodies that come to rest on each other, or in a trigger, still touch.
 */
struct FCollisionEvent
{
	ECollisionEventType Type = ECollisionEventType::Begin;
	FEntity EntityA;
	FEntity EntityB;
	/** True when either entity is a trigger. */
	bool bTrigger = false;
};

/**
 * What gameplay code, such as the script host, may do with a physics world: queries, forces and collision events.
 * FPhysicsWorld (the Physics module) implements it. Code that only needs this interface does not depend on the
 * physics module, which is optional.
 */
class IPhysicsWorld
{
public:
	virtual ~IPhysicsWorld() = default;

	/**
	 * Closest hit along a ray, ignoring triggers and, optionally, one entity. Direction need not be normalised. Mesh
	 * colliders are hit from the front of their triangles only; the other shapes are solid, also for a ray that starts
	 * inside one. Colliders in none of the Layers (see FColliderComponent::Layers) are passed through.
	 */
	virtual bool Raycast(const glm::vec3& Origin,
						 const glm::vec3& Direction,
						 float MaxDistance,
						 FRaycastHit& OutHit,
						 FEntity IgnoreEntity = NullEntity,
						 uint32 Layers = AllCollisionLayers) const = 0;

	/** Entities whose colliders overlap the sphere and are in one of the Layers. Triggers are included. */
	virtual std::vector<FEntity>
	OverlapSphere(const glm::vec3& Center, float Radius, uint32 Layers = AllCollisionLayers) const = 0;

	/**
	 * Force in newtons, applied at the centre of mass for the next step. Like the others below it returns false if the
	 * entity has no body that it can move: a dynamic one, or a character's, which torques do not turn.
	 */
	virtual bool AddForce(FEntity Entity, const glm::vec3& Force) = 0;
	/** Instant change of momentum (kg m/s) at the centre of mass. */
	virtual bool AddImpulse(FEntity Entity, const glm::vec3& Impulse) = 0;
	virtual bool AddTorque(FEntity Entity, const glm::vec3& Torque) = 0;
	virtual bool AddAngularImpulse(FEntity Entity, const glm::vec3& Impulse) = 0;

	virtual void SetGravity(const glm::vec3& NewGravity) = 0;
	virtual glm::vec3 GetGravity() const = 0;

	/** The collision events of the most recent step; the next step replaces them. */
	virtual const std::vector<FCollisionEvent>& GetCollisionEvents() const = 0;

	/**
	 * How many steps have run. A consumer that remembers it can tell whether GetCollisionEvents holds events it has
	 * not seen yet, so it handles each step's events exactly once.
	 */
	virtual uint64 GetStepCount() const = 0;
};

/** The surface of a collider, in world space. */
struct FColliderSurface
{
	/** Three for each triangle, counter-clockwise seen from outside. Round shapes are approximated. */
	std::vector<glm::vec3> Corners;
	/** The shape has no dents or holes and is solid: all shapes but EColliderShape::Mesh. */
	bool bConvex = true;
};

/** Finds the surface of an entity's collider; false for one that physics cannot make a shape for. */
using FColliderSurfaceSource = std::function<bool(const FScene& Scene, FEntity Entity, FColliderSurface& OutSurface)>;

/** An entity above this one has a physics body that moves it along, or could. */
bool HasBodyAbove(const FScene& Scene, FEntity Entity);

/** The entity has a collider that is solid and stays where it is, as ground and walls do. */
bool IsStaticCollider(const FScene& Scene, FEntity Entity);
