#pragma once

#include "Core/Entity.h"
#include "Core/LandscapeLibrary.h"
#include "Core/MeshData.h"
#include "Core/PhysicsTypes.h"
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
	/**
	 * Where the ConvexHull and Mesh colliders' meshes come from. Without it, entities with such colliders get no body.
	 * A mesh id must always stand for the same geometry: its shape is made once and kept.
	 */
	FMeshGeometrySource Meshes;
	/** Where the ground of landscapes comes from, which Mesh colliders on them have (GetColliderLandscape). */
	FLandscapeSource Landscapes;
};

/**
 * Rigid body simulation (Jolt Physics) driven by components. Entities with both an FRigidBodyComponent and an
 * FColliderComponent get a physics body; the world creates, updates and destroys bodies to match the scene, so
 * gameplay code only ever edits components. Dynamic bodies write their transform back into the scene (converted to
 * the parent's space for child entities); moving an entity's transform yourself teleports its body, or drives it
 * as a moving platform if the body is kinematic.
 *
 * Colliders on entities below such a one are parts of its body, or go along with it (FColliderComponent).
 *
 * An FCharacterComponent in place of the rigid body makes the entity a character, which finds its way through the
 * scene as the component describes. Forces and impulses move characters too, torques do not turn them.
 *
 * An entity whose collider cannot be made, such as a ConvexHull without a mesh, gets no body: the reason is logged
 * once, and it is tried again when the collider changes.
 */
class FPhysicsWorld final : public IPhysicsWorld
{
public:
	/** Returns nullptr (after logging) if Jolt cannot be set up. */
	static std::unique_ptr<FPhysicsWorld> Create(const FPhysicsWorldDesc& Desc = FPhysicsWorldDesc{});

	~FPhysicsWorld() override;

	FPhysicsWorld(const FPhysicsWorld&) = delete;
	FPhysicsWorld& operator=(const FPhysicsWorld&) = delete;

	/**
	 * Synchronises bodies with the scene, simulates DeltaSeconds and writes results back. Collision events from the
	 * step are available afterwards (the list is replaced on every call, which also counts as a step).
	 */
	void Step(FScene& Scene, double DeltaSeconds);

	void Follow(FScene& Scene) override;

	bool Raycast(const glm::vec3& Origin,
				 const glm::vec3& Direction,
				 float MaxDistance,
				 FRaycastHit& OutHit,
				 FEntity IgnoreEntity = NullEntity,
				 uint32 Layers = AllCollisionLayers) const override;
	std::vector<FEntity>
	OverlapSphere(const glm::vec3& Center, float Radius, uint32 Layers = AllCollisionLayers) const override;

	bool AddForce(FEntity Entity, const glm::vec3& Force) override;
	bool AddImpulse(FEntity Entity, const glm::vec3& Impulse) override;
	bool AddTorque(FEntity Entity, const glm::vec3& Torque) override;
	bool AddAngularImpulse(FEntity Entity, const glm::vec3& Impulse) override;

	void SetGravity(const glm::vec3& NewGravity) override;
	glm::vec3 GetGravity() const override;

	bool HasBody(FEntity Entity) const;
	uint32 GetNumBodies() const;

	const std::vector<FCollisionEvent>& GetCollisionEvents() const override { return CollisionEvents; }
	const std::vector<FJointBreakEvent>& GetJointBreakEvents() const override { return JointBreakEvents; }
	uint64 GetStepCount() const override { return StepCount; }

private:
	FPhysicsWorld();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
	std::vector<FCollisionEvent> CollisionEvents;
	std::vector<FJointBreakEvent> JointBreakEvents;
	uint64 StepCount = 0;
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
