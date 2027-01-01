#pragma once

// Private to the physics module, because it includes Jolt.

#include "Core/Components.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>

/** A character started or stopped touching a part of a body. The body may be gone when it stops. */
struct FCharacterTouch
{
	JPH::BodyID Character;
	JPH::BodyID Other;
	JPH::SubShapeID Part;
	bool bTouches = false;

	// How they met, when they start to touch.

	glm::vec3 Position{0.0f};
	/** Towards the character. */
	glm::vec3 Normal{0.0f};
	/** How fast they come together along the normal. */
	float Speed = 0.0f;
	/** The change of momentum that stops that. */
	float Impulse = 0.0f;
};

using FCharacterTouched = std::function<void(const FCharacterTouch& Touch)>;

/**
 * Moves one character through the physics world as its FCharacterComponent asks. Jolt's virtual character finds the way
 * around obstacles; this class decides the velocity, and what is left of it afterwards.
 *
 * The character has a kinematic body where it is, which the rest of the world collides with and which stands for the
 * character everywhere else. It exists as long as this object does.
 */
class FCharacter final : private JPH::CharacterContactListener
{
public:
	/**
	 * It walks with Shape, a single one, and has BodyShape to the rest of the world. Check GetBody afterwards.
	 * InOnTouch is called during Move and Settle only.
	 */
	FCharacter(JPH::PhysicsSystem& InSystem,
			   const JPH::Shape& Shape,
			   const JPH::Shape& BodyShape,
			   const glm::vec3& Position,
			   const glm::quat& Rotation,
			   JPH::ObjectLayer Layer,
			   FCharacterTouched InOnTouch);
	~FCharacter() override;

	FCharacter(const FCharacter&) = delete;
	FCharacter& operator=(const FCharacter&) = delete;

	/** Its body in the world; invalid if the world has no room for it. */
	JPH::BodyID GetBody() const { return Character->GetInnerBodyID(); }

	glm::vec3 GetPosition() const;
	/** The one it was left with by the last Move. */
	const glm::vec3& GetVelocity() const { return LastVelocity; }

	/** Keeps the velocity and where the character is, even if the new shape does not fit there. */
	void SetShape(const JPH::Shape& Shape, JPH::TempAllocator& Allocator);
	void SetBodyShape(const JPH::Shape& BodyShape) { Character->SetInnerBodyShape(&BodyShape); }
	/** Puts it somewhere else. What it stood on stays behind. */
	void Teleport(const glm::vec3& Position);
	void SetRotation(const glm::quat& Rotation);

	/** Momentum, in newton seconds, for the next step. */
	void AddImpulse(const glm::vec3& Impulse) { PendingImpulse += Impulse; }
	/** Newtons, for the whole of the next step. */
	void AddForce(const glm::vec3& Force) { PendingForce += Force; }

	/**
	 * Moves the character, and writes its velocity and whether it is on the ground to the component. To be called
	 * before the simulation step that moves everything else, when the bodies know the velocities they will have in it.
	 * Filter says which bodies it collides with.
	 */
	void Move(FCharacterComponent& Component,
			  const glm::vec3& Gravity,
			  float DeltaSeconds,
			  const JPH::BodyFilter& Filter,
			  JPH::TempAllocator& Allocator);

	/** Follows ground that moved down. To be called after the simulation step. */
	void Settle(float DeltaSeconds, const JPH::BodyFilter& Filter, JPH::TempAllocator& Allocator);

	/** The body it stands on; invalid in the air and on slopes that are too steep. */
	JPH::BodyID GetGroundBody() const;

private:
	// JPH::CharacterContactListener
	void OnAdjustBodyVelocity(const JPH::CharacterVirtual* Self,
							  const JPH::Body& Other,
							  JPH::Vec3& LinearVelocity,
							  JPH::Vec3& AngularVelocity) override;
	void OnContactAdded(const JPH::CharacterVirtual* Self,
						const JPH::BodyID& Other,
						const JPH::SubShapeID& Part,
						JPH::RVec3Arg Position,
						JPH::Vec3Arg Normal,
						JPH::CharacterContactSettings& Settings) override;
	void OnContactPersisted(const JPH::CharacterVirtual* Self,
							const JPH::BodyID& Other,
							const JPH::SubShapeID& Part,
							JPH::RVec3Arg Position,
							JPH::Vec3Arg Normal,
							JPH::CharacterContactSettings& Settings) override;
	void
	OnContactRemoved(const JPH::CharacterVirtual* Self, const JPH::BodyID& Other, const JPH::SubShapeID& Part) override;

	void ApplySettings(const FCharacterComponent& Component);
	/** Pushes the dynamic bodies in its way, towards the velocity it tries to have. */
	void PushBodies(const glm::vec3& Velocity, float Strength, float DeltaSeconds);
	/** Whether there is ground to walk on right below the character, no further down than Depth. */
	bool HasGroundBelow(float Depth, const JPH::BodyFilter& Filter) const;

	JPH::PhysicsSystem& System;
	FCharacterTouched OnTouch;
	JPH::Ref<JPH::CharacterVirtual> Character;

	/** Its horizontal velocity relative to the ground, as if the ground were level. Only means something on it. */
	glm::vec3 Walk{0.0f};
	/** The velocity of what it stands on, or stood on last: it keeps that when it leaves it. */
	glm::vec3 GroundVelocity{0.0f};
	/** Whether it stands on something it can walk on. */
	bool bOnGround = false;
	/** The velocity that the component was left with. */
	glm::vec3 LastVelocity{0.0f};
	glm::vec3 PendingImpulse{0.0f};
	glm::vec3 PendingForce{0.0f};
	/** Set while Jolt does not know what is around the character, because it or its shape is new there. */
	bool bArrived = true;
};
