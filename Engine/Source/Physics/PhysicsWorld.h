#pragma once

#include "Core/Entity.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

struct FPhysicsWorldDesc
{
	uint32 MaxBodies = 16384;
	/** 0 simulates on the calling thread (deterministic and easy to debug); more spreads work over a thread pool. */
	uint32 NumWorkerThreads = 0;
	glm::vec3 Gravity{0.0f, -9.81f, 0.0f};
};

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

struct FCollisionEvent
{
	ECollisionEventType Type = ECollisionEventType::Begin;
	FEntity EntityA;
	FEntity EntityB;
	/** True when either entity is a trigger. */
	bool bTrigger = false;
};

/**
 * Rigid body simulation (Jolt Physics) driven by components. Entities with both an FRigidBodyComponent and an
 * FColliderComponent get a physics body; the world creates, updates and destroys bodies to match the scene, so
 * gameplay code only ever edits components. Dynamic bodies write their transform back into the scene (converted to
 * the parent's space for child entities); moving an entity's transform yourself teleports its body, or drives it
 * as a moving platform if the body is kinematic.
 */
class FPhysicsWorld
{
public:
	/** Returns nullptr (after logging) if Jolt cannot be set up. */
	static std::unique_ptr<FPhysicsWorld> Create(const FPhysicsWorldDesc& Desc = FPhysicsWorldDesc{});

	~FPhysicsWorld();

	FPhysicsWorld(const FPhysicsWorld&) = delete;
	FPhysicsWorld& operator=(const FPhysicsWorld&) = delete;

	/**
	 * Synchronises bodies with the scene, simulates DeltaSeconds and writes results back. Collision events from the
	 * step are available afterwards (the list is replaced on every call).
	 */
	void Step(FScene& Scene, double DeltaSeconds);

	/** Closest hit along a ray, ignoring triggers and, optionally, one entity. Direction need not be normalised. */
	bool Raycast(const glm::vec3& Origin,
				 const glm::vec3& Direction,
				 float MaxDistance,
				 FRaycastHit& OutHit,
				 FEntity IgnoreEntity = NullEntity) const;

	/** Entities whose colliders overlap the sphere. Triggers are included. */
	std::vector<FEntity> OverlapSphere(const glm::vec3& Center, float Radius) const;

	/** Force in newtons, applied at the centre of mass for the next step. Returns false if the entity has no body. */
	bool AddForce(FEntity Entity, const glm::vec3& Force);
	/** Instant change of momentum (kg m/s) at the centre of mass. */
	bool AddImpulse(FEntity Entity, const glm::vec3& Impulse);
	bool AddTorque(FEntity Entity, const glm::vec3& Torque);
	bool AddAngularImpulse(FEntity Entity, const glm::vec3& Impulse);

	void SetGravity(const glm::vec3& NewGravity);
	glm::vec3 GetGravity() const;

	bool HasBody(FEntity Entity) const;
	uint32 GetNumBodies() const;

	const std::vector<FCollisionEvent>& GetCollisionEvents() const { return CollisionEvents; }

private:
	FPhysicsWorld();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
	std::vector<FCollisionEvent> CollisionEvents;
};

/** Runs an FPhysicsWorld from the fixed update of the engine loop. */
class FPhysicsSystem : public FSystem
{
public:
	explicit FPhysicsSystem(std::unique_ptr<FPhysicsWorld> InWorld) : World(std::move(InWorld)) {}

	void OnFixedUpdate(FScene& Scene, double FixedDeltaSeconds) override { World->Step(Scene, FixedDeltaSeconds); }

	FPhysicsWorld& GetWorld() { return *World; }
	const FPhysicsWorld& GetWorld() const { return *World; }

private:
	std::unique_ptr<FPhysicsWorld> World;
};
