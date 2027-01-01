#pragma once

// Private to the physics module, because it includes Jolt.

#include "Core/Components.h"
#include "Core/PhysicsTypes.h"
#include "Core/Scene.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/** What a joint needs to know of a body it holds. */
struct FJointBody
{
	JPH::BodyID Id;
	/** The pose and scale the scene gives it. */
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};
};

/** An entity's own body, or nullopt if it has none. */
using FJointBodyLookup = std::function<std::optional<FJointBody>(FEntity Entity)>;

/** Keeps a constraint for every FJointComponent of a scene whose bodies exist. */
class FJointSet
{
public:
	explicit FJointSet(JPH::PhysicsSystem& InSystem) : System(InSystem) {}
	~FJointSet();

	FJointSet(const FJointSet&) = delete;
	FJointSet& operator=(const FJointSet&) = delete;

	/** Makes the constraints match the scene. To be called before each step, when the bodies match it already. */
	void Sync(const FScene& Scene, const FJointBodyLookup& FindBody);

	/** Lets go of a body that is about to be destroyed. Its joints come back as they were if it is made again. */
	void ReleaseBody(JPH::BodyID Body);

	/**
	 * Breaks the joints that were pulled harder than they bear in the step that ended, whose last part took
	 * DeltaSeconds: they let go, and their components are bBroken.
	 */
	std::vector<FJointBreakEvent> BreakOverloaded(FScene& Scene, float DeltaSeconds);

	/** Writes FJointComponent::Position. To be called after each step. */
	void WriteBack(FScene& Scene) const;

	/** Whether the bodies are joined by a joint that keeps them from colliding. Safe from any thread during a step. */
	bool ShouldIgnoreContacts(JPH::BodyID A, JPH::BodyID B) const;

private:
	/** An end of a joint: a point and directions, in metres in the space of a body, unscaled. */
	struct FFrame
	{
		glm::vec3 Point{0.0f};
		glm::vec3 Axis{0.0f, 1.0f, 0.0f};
		/** Perpendicular to Axis. */
		glm::vec3 Normal{1.0f, 0.0f, 0.0f};
	};

	/** What the frames are made from: as long as it stays the same, so do they. */
	struct FPlacement
	{
		EJointType Type = EJointType::Fixed;
		/** The entities with the bodies; Connected is null for the world. */
		FEntity Owner;
		FEntity Connected;
		glm::vec3 OwnerPoint{0.0f};
		glm::vec3 OwnerAxis{0.0f};
		glm::vec3 ConnectedPoint{0.0f};
		glm::vec3 ConnectedScale{1.0f};

		bool operator==(const FPlacement&) const = default;
	};

	struct FJoint
	{
		/** The component as the constraint has it. */
		FJointComponent Settings;
		std::optional<FPlacement> Placement;
		FFrame OwnerFrame;
		FFrame ConnectedFrame;
		/** How far apart the points of a Distance joint were when it was made. */
		float RestDistance = 0.0f;
		JPH::BodyID OwnerBody;
		/** Invalid for the world. */
		JPH::BodyID ConnectedBody;
		JPH::Ref<JPH::TwoBodyConstraint> Constraint;
		/** Why there is no constraint, as it was logged. */
		std::string Problem;
	};

	/** The body an entity is part of, its own or the one of the closest parent that has one. */
	struct FAttachment
	{
		FEntity Entity;
		FJointBody Body;
		/** From the space of the entity asked about to the one of the entity with the body. */
		glm::mat4 ToBody{1.0f};
	};

	static std::optional<FAttachment>
	FindAttachment(const FScene& Scene, FEntity Entity, const FJointBodyLookup& FindBody);
	void
	SyncJoint(const FScene& Scene, FEntity Entity, const FJointComponent& Component, const FJointBodyLookup& FindBody);
	/** Works out the joint's frames from where the bodies are now. */
	static void Place(FJoint& Joint, const FPlacement& Placement, const FJointBody& Owner, const FJointBody& Connected);
	void CreateConstraint(FJoint& Joint);
	/** What the joint did in the last step to hold the bodies: newton seconds, and newton metre seconds. */
	static std::pair<float, float> GetImpulses(const FJoint& Joint);
	/** Gives the constraint the limits, spring and motor of the joint's settings. */
	static void Tune(FJoint& Joint);
	void Release(FJoint& Joint);
	void WakeBodies(const FJoint& Joint);
	void UpdateIgnoredPairs();

	JPH::PhysicsSystem& System;
	std::unordered_map<FEntity, FJoint> Joints;
	/** The pairs of bodies that are joined and do not collide, the lower id first, sorted. */
	std::vector<std::pair<JPH::BodyID, JPH::BodyID>> IgnoredPairs;
	bool bIgnoredPairsChanged = false;
};
