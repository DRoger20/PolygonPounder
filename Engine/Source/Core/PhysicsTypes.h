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
	/** The entity whose collider it is: Entity, or one below it whose collider is a part of its body. */
	FEntity Collider;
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

	// The rest is about how they met, and only means something for Begin.

	/** The entities whose colliders met: EntityA and EntityB, or ones below them whose colliders are parts of them. */
	FEntity ColliderA = NullEntity;
	FEntity ColliderB = NullEntity;
	/** Where they met, in world space. */
	glm::vec3 Position{0.0f};
	/** Points from EntityB's surface to EntityA. */
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
	/** How fast they came together there, in metres per second along Normal. */
	float Speed = 0.0f;
	/** How hard that was, in newton seconds: the change of momentum that stopped them. 0 for triggers. */
	float Impulse = 0.0f;
};

/** A joint that was pulled harder than its BreakForce or BreakTorque. */
struct FJointBreakEvent
{
	/** The entity with the FJointComponent, which is bBroken now. */
	FEntity Joint;
	/** The entities with the two bodies that it held together; EntityB is null for the world. */
	FEntity EntityA;
	FEntity EntityB;
	/** What pulled at it: newtons, or newton metres if it was twisted off. */
	float Load = 0.0f;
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
	 * Takes the scene's bodies and colliders as they are now, without any time passing: nothing moves, and nothing in
	 * the scene changes. For queries about a scene that does not play, as in the editor.
	 */
	virtual void Follow(FScene& Scene) = 0;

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

	/** The joints that broke in the most recent step; the next step replaces them. */
	virtual const std::vector<FJointBreakEvent>& GetJointBreakEvents() const = 0;

	/**
	 * How many steps have run. A consumer that remembers it can tell whether GetCollisionEvents and
	 * GetJointBreakEvents hold events it has not seen yet, so it handles each step's events exactly once.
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

/**
 * The landscape that an entity's collider has the ground of: a Mesh collider that names no mesh, on an entity with a
 * landscape and without a MeshRenderer. InvalidLandscapeId for all others.
 */
FLandscapeId GetColliderLandscape(const FRegistry& Registry, FEntity Entity);

/** The closest entity above this one that has an FRigidBodyComponent or an FCharacterComponent, or null. */
FEntity FindBodyAbove(const FScene& Scene, FEntity Entity);

/** How physics takes the collider of an entity into account. */
enum class EColliderRole : uint8
{
	/** It is the shape of its entity's own body, or a part of that. */
	OwnBody,
	/** It is a part of the body of FindBodyAbove: one body of several shapes. */
	PartOfBody,
	/** It has a body of its own that goes along with the one of FindBodyAbove, and never touches that. */
	Follower,
};

/** What becomes of the collider of an entity: see FColliderComponent. */
EColliderRole GetColliderRole(const FScene& Scene, FEntity Entity);

/** The entity has a collider that is solid and stays where it is, as ground and walls do. */
bool IsStaticCollider(const FScene& Scene, FEntity Entity);
