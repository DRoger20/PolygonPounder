#include "Physics/Character.h"

#include "Physics/JoltConversions.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
using EGroundState = JPH::CharacterBase::EGroundState;

glm::vec3 GetHorizontal(const glm::vec3& V)
{
	return glm::vec3(V.x, 0.0f, V.z);
}

glm::vec3 MoveTowards(const glm::vec3& From, const glm::vec3& To, float MaxDistance)
{
	const glm::vec3 Way = To - From;
	const float Distance = glm::length(Way);
	return Distance <= MaxDistance ? To : From + Way * (MaxDistance / Distance);
}

/**
 * Whether a body moves the character when it runs into it: kinematic ones do, and whatever it stands on. Dynamic bodies
 * and other characters only stop it, or a light ball would push it around as a lorry does.
 */
bool CanPush(const JPH::CharacterVirtual& Character, const JPH::Body& Other, JPH::Vec3Arg NormalFromOther)
{
	const bool bIsCharacter = Other.GetUserData() != 0;
	return (Other.IsKinematic() && !bIsCharacter) || !Character.IsSlopeTooSteep(NormalFromOther);
}

/** Something the character touches. */
struct FObstacle
{
	/** Away from the obstacle. */
	glm::vec3 Normal{0.0f};
	/** The velocity with which it holds the character back, or pushes it. */
	glm::vec3 Velocity{0.0f};
	/** Whether the character can walk on it. */
	bool bGround = false;
};

std::vector<FObstacle> FindObstacles(const JPH::CharacterVirtual& Character, const JPH::BodyLockInterface& BodyLocks)
{
	std::vector<FObstacle> Obstacles;
	for (const JPH::CharacterVirtual::Contact& Contact : Character.GetActiveContacts())
	{
		if (!Contact.mHadCollision || Contact.mWasDiscarded)
		{
			continue;
		}
		const JPH::BodyLockRead Lock(BodyLocks, Contact.mBodyB);
		if (!Lock.Succeeded())
		{
			continue;
		}
		const JPH::Body& Body = Lock.GetBody();
		FObstacle Obstacle;
		Obstacle.bGround = !Character.IsSlopeTooSteep(Contact.mSurfaceNormal);
		Obstacle.Normal = ToGlm(Contact.mContactNormal);
		// A dynamic body has been pushed since the contact was found.
		Obstacle.Velocity =
			ToGlm(Body.IsDynamic() ? Body.GetPointVelocity(Contact.mPosition) : Contact.mLinearVelocity);
		if (!CanPush(Character, Body, Contact.mContactNormal))
		{
			Obstacle.Velocity -= std::max(glm::dot(Obstacle.Velocity, Obstacle.Normal), 0.0f) * Obstacle.Normal;
		}
		Obstacles.push_back(Obstacle);
	}
	return Obstacles;
}

/** What is left of a velocity that runs into obstacles. */
glm::vec3 Block(glm::vec3 Velocity, const std::vector<FObstacle>& Obstacles)
{
	// Being stopped by one can mean running into another. A few rounds settle corners.
	for (int32 Round = 0; Round < 4; ++Round)
	{
		for (const FObstacle& Obstacle : Obstacles)
		{
			Velocity += std::max(glm::dot(Obstacle.Velocity - Velocity, Obstacle.Normal), 0.0f) * Obstacle.Normal;
		}
	}
	return Velocity;
}

/**
 * What is left of walking, horizontally, when there are walls and other things in the way that are no ground. Walked is
 * how fast it got ahead in fact: what did not stop it is the edge of a step that it climbed.
 */
glm::vec3 BlockWalk(const glm::vec3& Walk,
					const glm::vec3& Walked,
					const glm::vec3& GroundVelocity,
					const std::vector<FObstacle>& Obstacles)
{
	std::vector<FObstacle> Walls;
	for (const FObstacle& Obstacle : Obstacles)
	{
		const glm::vec3 Normal = GetHorizontal(Obstacle.Normal);
		const float Length = glm::length(Normal);
		if (!Obstacle.bGround && Length > 0.01f && glm::dot(Walked, Normal) > 0.9f * glm::dot(Walk, Normal))
		{
			Walls.push_back({Normal / Length, GetHorizontal(Obstacle.Velocity - GroundVelocity), false});
		}
	}
	return Block(Walk, Walls);
}

/** The velocity that walking horizontally takes along the ground: as fast, but up or down with it. */
glm::vec3 FollowGround(const glm::vec3& Walk, const std::vector<FObstacle>& Obstacles)
{
	// Where several grounds meet, the one that rises the most is in the way.
	float Rise = -FLT_MAX;
	for (const FObstacle& Obstacle : Obstacles)
	{
		if (Obstacle.bGround && Obstacle.Normal.y > 0.1f)
		{
			Rise = std::max(Rise, -glm::dot(Walk, Obstacle.Normal) / Obstacle.Normal.y);
		}
	}
	const float Speed = glm::length(Walk);
	if (Rise == -FLT_MAX || Speed == 0.0f)
	{
		return Walk;
	}
	const glm::vec3 Along(Walk.x, Rise, Walk.z);
	return Along * (Speed / glm::length(Along));
}
} // namespace

FCharacter::FCharacter(JPH::PhysicsSystem& InSystem,
					   const JPH::Shape& Shape,
					   const JPH::Shape& BodyShape,
					   const glm::vec3& Position,
					   const glm::quat& Rotation,
					   JPH::ObjectLayer Layer,
					   FCharacterTouched InOnTouch)
	: System(InSystem), OnTouch(std::move(InOnTouch))
{
	JPH::CharacterVirtualSettings Settings;
	Settings.mShape = &Shape;
	Settings.mInnerBodyShape = &BodyShape;
	Settings.mInnerBodyLayer = Layer;
	Settings.mBackFaceMode = JPH::EBackFaceMode::IgnoreBackFaces;
	// The user data tells the bodies of characters from the others.
	Character = new JPH::CharacterVirtual(
		&Settings, ToJolt(Position), ToJolt(Rotation), reinterpret_cast<JPH::uint64>(this), &System);
	Character->SetListener(this);
}

FCharacter::~FCharacter() = default;

glm::vec3 FCharacter::GetPosition() const
{
	return ToGlm(JPH::Vec3(Character->GetPosition()));
}

void FCharacter::SetShape(const JPH::Shape& Shape, JPH::TempAllocator& Allocator)
{
	Character->SetShape(&Shape, FLT_MAX, {}, {}, {}, {}, Allocator);
	bArrived = true;
}

void FCharacter::Teleport(const glm::vec3& Position)
{
	Character->SetPosition(ToJolt(Position));
	GroundVelocity = glm::vec3(0.0f);
	bArrived = true;
}

void FCharacter::SetRotation(const glm::quat& Rotation)
{
	Character->SetRotation(ToJolt(Rotation));
}

void FCharacter::ApplySettings(const FCharacterComponent& Component)
{
	Character->SetMaxSlopeAngle(glm::radians(std::clamp(Component.MaxSlope, 1.0f, 85.0f)));
	Character->SetMass(std::max(Component.Mass, 1e-3f));
}

void FCharacter::PushBodies(const glm::vec3& Velocity, float Strength, float DeltaSeconds)
{
	for (const JPH::CharacterVirtual::Contact& Contact : Character->GetActiveContacts())
	{
		if (!Contact.mHadCollision || Contact.mWasDiscarded || Contact.mMotionTypeB != JPH::EMotionType::Dynamic ||
			!Character->IsSlopeTooSteep(Contact.mSurfaceNormal))
		{
			continue;
		}
		const JPH::BodyLockWrite Lock(System.GetBodyLockInterface(), Contact.mBodyB);
		if (!Lock.Succeeded())
		{
			continue;
		}
		const JPH::Body& Body = Lock.GetBody();
		const JPH::Vec3 Away = -Contact.mContactNormal;
		const float Closing = (ToJolt(Velocity) - Body.GetPointVelocity(Contact.mPosition)).Dot(Away);
		if (Closing <= 0.0f)
		{
			continue;
		}
		// Bodies that can turn away are easier to move than their mass says.
		const JPH::Vec3 Arm = JPH::Vec3(Contact.mPosition - Body.GetCenterOfMassPosition()).Cross(Away);
		const float InverseMass =
			Body.GetMotionProperties()->GetInverseMass() + Body.GetInverseInertia().Multiply3x3(Arm).Dot(Arm);
		JPH::Vec3 Impulse = Away * std::min(Closing / InverseMass, Strength * DeltaSeconds);
		// What is below it feels its weight, which Jolt sees to.
		Impulse.SetY(std::max(Impulse.GetY(), 0.0f));
		System.GetBodyInterfaceNoLock().AddImpulse(Contact.mBodyB, Impulse, Contact.mPosition);
	}
}

bool FCharacter::HasGroundBelow(float Depth, const JPH::BodyFilter& Filter) const
{
	const JPH::AABox Bounds = Character->GetTransformedShape().GetWorldSpaceBounds();
	const JPH::RVec3 Middle(Bounds.GetCenter());
	const JPH::RRayCast Ray(Middle, JPH::Vec3(0.0f, -Bounds.GetExtent().GetY() - Depth, 0.0f));
	JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> Collector;
	System.GetNarrowPhaseQuery().CastRay(Ray, JPH::RayCastSettings(), Collector, {}, {}, Filter);
	if (!Collector.HadHit())
	{
		return false;
	}
	const JPH::RayCastResult& Hit = Collector.mHit;
	const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Hit.mBodyID);
	return Lock.Succeeded() && !Character->IsSlopeTooSteep(Lock.GetBody().GetWorldSpaceSurfaceNormal(
								   Hit.mSubShapeID2, Ray.GetPointOnRay(Hit.mFraction)));
}

JPH::BodyID FCharacter::GetGroundBody() const
{
	return bOnGround ? Character->GetGroundBodyID() : JPH::BodyID();
}

void FCharacter::Move(FCharacterComponent& Component,
					  const glm::vec3& Gravity,
					  float DeltaSeconds,
					  const JPH::BodyFilter& Filter,
					  JPH::TempAllocator& Allocator)
{
	ApplySettings(Component);
	if (bArrived)
	{
		Character->RefreshContacts({}, {}, Filter, {}, Allocator);
		bArrived = false;
		bOnGround = Character->GetGroundState() == EGroundState::OnGround;
	}
	else
	{
		Character->UpdateGroundVelocity();
	}
	if (bOnGround)
	{
		GroundVelocity = ToGlm(Character->GetGroundVelocity());
	}

	// ---- The velocity it tries to move with ----
	const glm::vec3 Pull = Gravity * Component.GravityScale;
	const glm::vec3 Pushed =
		Component.Velocity - LastVelocity + (PendingImpulse + PendingForce * DeltaSeconds) / Character->GetMass();
	PendingImpulse = glm::vec3(0.0f);
	PendingForce = glm::vec3(0.0f);
	glm::vec3 Velocity = LastVelocity + Pushed;

	// It leaves the ground when what pushes it up is stronger than gravity.
	const bool bWalks = bOnGround && Pull.y < 0.0f && Pushed.y <= -Pull.y * DeltaSeconds;
	const float Acceleration = std::max(Component.Acceleration, 0.0f) * DeltaSeconds;
	const float AirAcceleration = std::max(Component.AirAcceleration, 0.0f) * DeltaSeconds;
	if (bWalks)
	{
		Walk = MoveTowards(Walk + GetHorizontal(Pushed), GetHorizontal(Component.Move), Acceleration);
		Velocity = GroundVelocity + FollowGround(Walk, FindObstacles(*Character, System.GetBodyLockInterface()));
	}
	else if (Pull == glm::vec3(0.0f))
	{
		Velocity = MoveTowards(Velocity, Component.Move, Acceleration);
	}
	else
	{
		const glm::vec3 Steered =
			MoveTowards(GetHorizontal(Velocity), GetHorizontal(GroundVelocity + Component.Move), AirAcceleration);
		Velocity = glm::vec3(Steered.x, Velocity.y, Steered.z) + Pull * DeltaSeconds;
	}

	// ---- Move ----
	const glm::vec3 Start = GetPosition();
	JPH::CharacterVirtual::ExtendedUpdateSettings Steps;
	const float StepHeight = std::max(Component.StepHeight, 0.0f);
	// Even without steps it has to follow ground that curves away from it.
	Steps.mStickToFloorStepDown = JPH::Vec3(0.0f, bWalks ? -std::max(StepHeight, 0.05f) : 0.0f, 0.0f);
	Steps.mWalkStairsStepUp = JPH::Vec3(0.0f, bWalks ? StepHeight : 0.0f, 0.0f);
	Character->StartTrackingContactChanges();
	// Ground that sinks is still in its way. It follows in Settle.
	const float Sinking = bWalks ? std::min(GroundVelocity.y, 0.0f) : 0.0f;
	Character->SetLinearVelocity(ToJolt(Velocity - glm::vec3(0.0f, Sinking, 0.0f)));
	Character->ExtendedUpdate(DeltaSeconds, ToJolt(Pull), Steps, {}, {}, Filter, {}, Allocator);
	if (bWalks && !Character->IsSupported())
	{
		// Jolt lets it fly off the top of a slope that it walked up.
		Character->StickToFloor(Steps.mStickToFloorStepDown, {}, {}, Filter, {}, Allocator);
	}
	Character->FinishTrackingContactChanges();
	PushBodies(Velocity, std::max(Component.PushForce, 0.0f), DeltaSeconds);
	// On the edges of steps it touches nothing it could stand on, but it walks over them.
	const EGroundState State = Character->GetGroundState();
	bOnGround = State == EGroundState::OnGround ||
				(bWalks && State != EGroundState::InAir && HasGroundBelow(StepHeight, Filter));

	// ---- The velocity it is left with ----
	const std::vector<FObstacle> Obstacles = FindObstacles(*Character, System.GetBodyLockInterface());
	if (bOnGround && Pull.y < 0.0f)
	{
		GroundVelocity = ToGlm(Character->GetGroundVelocity());
		if (!bWalks)
		{
			// It landed.
			Walk = GetHorizontal(Velocity - GroundVelocity);
		}
		const glm::vec3 Walked = (GetPosition() - Start) / DeltaSeconds - GroundVelocity;
		Walk = BlockWalk(Walk, Walked, GroundVelocity, Obstacles);
		Velocity = GroundVelocity + FollowGround(Walk, Obstacles);
	}
	else
	{
		Velocity = Block(Velocity, Obstacles);
	}
	LastVelocity = Velocity;
	Component.Velocity = Velocity;
	Component.bOnGround = bOnGround;
}

void FCharacter::Settle(float DeltaSeconds, const JPH::BodyFilter& Filter, JPH::TempAllocator& Allocator)
{
	if (bOnGround && GroundVelocity.y < 0.0f)
	{
		const float Depth = -GroundVelocity.y * DeltaSeconds + Character->GetCharacterPadding();
		Character->StickToFloor(JPH::Vec3(0.0f, -Depth, 0.0f), {}, {}, Filter, {}, Allocator);
	}
}

void FCharacter::OnAdjustBodyVelocity(const JPH::CharacterVirtual*,
									  const JPH::Body& Other,
									  JPH::Vec3& LinearVelocity,
									  JPH::Vec3&)
{
	// The bodies of characters are put where the characters are, so they have no velocity themselves.
	if (Other.GetUserData() != 0)
	{
		LinearVelocity = ToJolt(reinterpret_cast<const FCharacter*>(Other.GetUserData())->LastVelocity);
	}
}

void FCharacter::OnContactAdded(const JPH::CharacterVirtual* Self,
								const JPH::BodyID& Other,
								const JPH::SubShapeID& Part,
								JPH::RVec3Arg Position,
								JPH::Vec3Arg Normal,
								JPH::CharacterContactSettings& Settings)
{
	FCharacterTouch Touch{GetBody(), Other, Part, true};
	Touch.Position = ToGlm(JPH::Vec3(Position));
	Touch.Normal = -ToGlm(Normal);
	{
		const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Other);
		if (Lock.Succeeded())
		{
			const JPH::Body& Body = Lock.GetBody();
			const glm::vec3 Velocity = Body.GetUserData() != 0
										   ? reinterpret_cast<const FCharacter*>(Body.GetUserData())->GetVelocity()
										   : ToGlm(Body.GetPointVelocity(Position));
			Touch.Speed = std::max(glm::dot(Velocity - ToGlm(Self->GetLinearVelocity()), Touch.Normal), 0.0f);
			const float InverseMass = Body.IsDynamic() ? Body.GetMotionProperties()->GetInverseMass() : 0.0f;
			Touch.Impulse = Touch.Speed / (1.0f / Self->GetMass() + InverseMass);
		}
	}
	OnTouch(Touch);
	OnContactPersisted(Self, Other, Part, Position, Normal, Settings);
}

void FCharacter::OnContactPersisted(const JPH::CharacterVirtual*,
									const JPH::BodyID& Other,
									const JPH::SubShapeID&,
									JPH::RVec3Arg,
									JPH::Vec3Arg Normal,
									JPH::CharacterContactSettings& Settings)
{
	const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Other);
	Settings.mCanPushCharacter = Lock.Succeeded() && CanPush(*Character, Lock.GetBody(), -Normal);
	// Jolt pushes once for every attempt to get past a body, which adds up. PushBodies does it once.
	Settings.mCanReceiveImpulses = false;
}

void FCharacter::OnContactRemoved(const JPH::CharacterVirtual*, const JPH::BodyID& Other, const JPH::SubShapeID& Part)
{
	OnTouch(FCharacterTouch{GetBody(), Other, Part, false});
}
