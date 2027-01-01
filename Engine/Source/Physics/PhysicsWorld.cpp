#include "Physics/PhysicsWorld.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Physics/Character.h"
#include "Physics/ColliderShapes.h"
#include "Physics/Joints.h"
#include "Physics/JoltConversions.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
// ---- Jolt's object layers: static geometry only collides with things that move. Games' layers: FLayerFilter ----

namespace ObjectLayers
{
constexpr JPH::ObjectLayer NonMoving = 0;
constexpr JPH::ObjectLayer Moving = 1;
} // namespace ObjectLayers

namespace BroadPhaseLayers
{
constexpr JPH::BroadPhaseLayer NonMoving(0);
constexpr JPH::BroadPhaseLayer Moving(1);
constexpr JPH::uint Count = 2;
} // namespace BroadPhaseLayers

class FObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
{
public:
	bool ShouldCollide(JPH::ObjectLayer A, JPH::ObjectLayer B) const override
	{
		return A == ObjectLayers::Moving || B == ObjectLayers::Moving;
	}
};

class FBroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
{
public:
	JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }

	JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer Layer) const override
	{
		return Layer == ObjectLayers::NonMoving ? BroadPhaseLayers::NonMoving : BroadPhaseLayers::Moving;
	}

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
	const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer Layer) const override
	{
		return Layer == BroadPhaseLayers::NonMoving ? "NonMoving" : "Moving";
	}
#endif
};

class FObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
	bool ShouldCollide(JPH::ObjectLayer Layer, JPH::BroadPhaseLayer BroadPhaseLayer) const override
	{
		return Layer == ObjectLayers::Moving || BroadPhaseLayer == BroadPhaseLayers::Moving;
	}
};

// ---- Conversions ----

bool NearlyEqual(const glm::vec3& A, const glm::vec3& B, float Tolerance)
{
	return glm::all(glm::lessThanEqual(glm::abs(A - B), Tolerance * (glm::vec3(1.0f) + glm::abs(B))));
}

bool NearlyEqual(const glm::quat& A, const glm::quat& B)
{
	const glm::quat Other = glm::dot(A, B) < 0.0f ? -B : B;
	return glm::length(glm::vec4(A.x - Other.x, A.y - Other.y, A.z - Other.z, A.w - Other.w)) < 1e-5f;
}

/** One of the colliders that a body is made of. */
struct FPart
{
	FEntity Entity;
	float Friction = 0.0f;
	float Restitution = 0.0f;
};

/** What the callbacks during a step want to know about bodies besides what Jolt does. Nobody changes it meanwhile. */
class FBodyFacts
{
public:
	/**
	 * The parts of the bodies that have colliders of other entities in them, in the order of their shapes; by body, as
	 * all here. The body's shape is a compound if there are several.
	 */
	std::unordered_map<uint32, std::vector<FPart>> Parts;
	/** Of bodies that go along with another one (EColliderRole::Follower), and of that, the entity of that one. */
	std::unordered_map<uint32, FEntity> Families;

	/** The part of a body that a part of its shape belongs to, or nullptr if the body is a single collider. */
	const FPart* FindPart(const JPH::Body& Body, const JPH::SubShapeID& SubShape) const
	{
		if (Parts.empty())
		{
			return nullptr;
		}
		const auto Found = Parts.find(Body.GetID().GetIndexAndSequenceNumber());
		if (Found == Parts.end())
		{
			return nullptr;
		}
		size_t Index = 0;
		if (Body.GetShape()->GetSubType() == JPH::EShapeSubType::StaticCompound)
		{
			JPH::SubShapeID Remainder;
			Index = static_cast<const JPH::StaticCompoundShape*>(Body.GetShape())
						->GetSubShapeIndexFromID(SubShape, Remainder);
		}
		return Index < Found->second.size() ? &Found->second[Index] : nullptr;
	}

	/** The entity that a body goes along with, or its own if others go along with it, or null. */
	FEntity FindFamily(JPH::BodyID Body) const
	{
		const auto Found = Families.find(Body.GetIndexAndSequenceNumber());
		return Found != Families.end() ? Found->second : NullEntity;
	}

	/** Whether two bodies never touch, because one goes along with the other or both with the same. */
	bool AreFamily(JPH::BodyID A, JPH::BodyID B) const
	{
		if (Families.empty())
		{
			return false;
		}
		const FEntity Family = FindFamily(A);
		return !Family.IsNull() && Family == FindFamily(B);
	}
};

/** How two bodies met. */
struct FImpact
{
	FEntity ColliderA;
	FEntity ColliderB;
	glm::vec3 Position{0.0f};
	/** Towards the first body. */
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
	float Speed = 0.0f;
	float Impulse = 0.0f;
};

/**
 * Turns Jolt's contacts into bodies that start and stop touching. Jolt reports contacts between parts of shapes, such
 * as single triangles of a mesh: a body that slides across one ends and begins contacts all the time without ever
 * leaving it. The callbacks arrive on worker threads in the middle of a step, so they only take notes.
 */
class FContactListener final : public JPH::ContactListener
{
public:
	struct FRawEvent
	{
		ECollisionEventType Type;
		uint32 BodyA;
		uint32 BodyB;
		bool bSensor;
		/** For Begin. */
		FImpact Impact;
	};

	/** The joints that keep bodies from colliding. They have to outlive every step. */
	const FJointSet* Joints = nullptr;
	FBodyFacts Facts;

	JPH::ValidateResult
	OnContactValidate(const JPH::Body& A, const JPH::Body& B, JPH::RVec3Arg, const JPH::CollideShapeResult&) override
	{
		return Joints->ShouldIgnoreContacts(A.GetID(), B.GetID()) || Facts.AreFamily(A.GetID(), B.GetID())
				   ? JPH::ValidateResult::RejectAllContactsForThisBodyPair
				   : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
	}

	void OnContactAdded(const JPH::Body& A,
						const JPH::Body& B,
						const JPH::ContactManifold& Manifold,
						JPH::ContactSettings& Settings) override
	{
		CombineMaterials(A, B, Manifold, Settings);
		const bool bSensor = A.IsSensor() || B.IsSensor();
		FImpact Impact;
		// Touches does not change during a step.
		if (!Touches.contains({A.GetID().GetIndexAndSequenceNumber(), B.GetID().GetIndexAndSequenceNumber()}))
		{
			Impact = MeasureImpact(A, B, Manifold, Settings, bSensor);
		}
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back(
			{{JPH::BodyID(), JPH::SubShapeIDPair(A.GetID(), Manifold.mSubShapeID1, B.GetID(), Manifold.mSubShapeID2)},
			 true,
			 bSensor,
			 Impact});
	}

	void OnContactPersisted(const JPH::Body& A,
							const JPH::Body& B,
							const JPH::ContactManifold& Manifold,
							JPH::ContactSettings& Settings) override
	{
		CombineMaterials(A, B, Manifold, Settings);
	}

	void OnContactRemoved(const JPH::SubShapeIDPair& Parts) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back({{JPH::BodyID(), Parts}, false, false, {}});
	}

	/**
	 * For what Jolt's characters run into, which is not part of the simulation. Triggers are. The impact is null when
	 * they part, and has the character as its first body.
	 */
	void OnCharacterTouch(JPH::BodyID Character, JPH::BodyID Other, JPH::SubShapeID Part, const FImpact* Impact)
	{
		// The lower id comes first, as in the simulation.
		const JPH::SubShapeIDPair Parts = Character < Other
											  ? JPH::SubShapeIDPair(Character, JPH::SubShapeID(), Other, Part)
											  : JPH::SubShapeIDPair(Other, Part, Character, JPH::SubShapeID());
		FImpact Ordered = Impact != nullptr ? *Impact : FImpact();
		if (Other < Character)
		{
			std::swap(Ordered.ColliderA, Ordered.ColliderB);
			Ordered.Normal = -Ordered.Normal;
		}
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back({{Character, Parts}, Impact != nullptr, false, Ordered});
	}

	/** Ends what a character touched, because it is about to be destroyed. */
	void OnCharacterGone(JPH::BodyID Character)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		for (const auto& [Bodies, Touch] : Touches)
		{
			for (const FContact& Contact : Touch.Contacts)
			{
				if (Contact.Character == Character)
				{
					Changes.push_back({Contact, false, false, {}});
				}
			}
		}
	}

	/** Whether a body exists and does not move, so that it reports no contacts: it is asleep, or static. */
	using FIsAtRest = std::function<bool(uint32 Body)>;

	/** To be called before every step: finds the pairs at rest that the step will report again if they still touch. */
	void BeginStep(const FIsAtRest& IsAtRest)
	{
		std::erase_if(Resting,
					  [&](const FBodyPair& Bodies)
					  {
						  const bool bRest = IsAtRest(Bodies.first) && IsAtRest(Bodies.second);
						  if (!bRest)
						  {
							  Woken.push_back(Bodies);
						  }
						  return !bRest;
					  });
	}

	/**
	 * To be called after every step: the bodies that started or stopped touching, in the order of their first change.
	 * Bodies that did both, meeting and parting within a step, have an event for each. Jolt removes the contacts of
	 * bodies that fall asleep, but those still touch.
	 */
	std::vector<FRawEvent> TakeEvents(const FIsAtRest& IsAtRest)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		struct FChangedPair
		{
			FBodyPair Bodies;
			bool bTouchedBefore;
			/** The hardest one. */
			FImpact Impact;
		};
		std::vector<FChangedPair> ChangedPairs;
		std::map<FBodyPair, size_t> Seen;
		for (const FBodyPair& Bodies : Woken)
		{
			Seen.emplace(Bodies, ChangedPairs.size());
			ChangedPairs.push_back({Bodies, true, {}});
		}
		Woken.clear();
		for (const FContactChange& Change : Changes)
		{
			const FBodyPair Bodies(Change.Contact.Parts.GetBody1ID().GetIndexAndSequenceNumber(),
								   Change.Contact.Parts.GetBody2ID().GetIndexAndSequenceNumber());
			const auto [Place, bNew] = Seen.emplace(Bodies, ChangedPairs.size());
			if (bNew)
			{
				ChangedPairs.push_back({Bodies, Touches.contains(Bodies), Change.Impact});
			}
			else if (Change.bAdded && Change.Impact.Impulse > ChangedPairs[Place->second].Impact.Impulse)
			{
				ChangedPairs[Place->second].Impact = Change.Impact;
			}
			FTouch& Touch = Touches[Bodies];
			if (Change.bAdded)
			{
				Touch.Contacts.insert(Change.Contact);
				Touch.bSensor = Change.bSensor;
			}
			else
			{
				Touch.Contacts.erase(Change.Contact);
			}
		}
		Changes.clear();

		std::vector<FRawEvent> Events;
		for (const FChangedPair& Pair : ChangedPairs)
		{
			const auto Found = Touches.find(Pair.Bodies);
			const bool bSensor = Found->second.bSensor;
			if (!Pair.bTouchedBefore)
			{
				Events.push_back(
					{ECollisionEventType::Begin, Pair.Bodies.first, Pair.Bodies.second, bSensor, Pair.Impact});
			}
			if (!Found->second.Contacts.empty())
			{
				continue;
			}
			if (IsAtRest(Pair.Bodies.first) && IsAtRest(Pair.Bodies.second))
			{
				Resting.insert(Pair.Bodies);
			}
			else
			{
				Events.push_back({ECollisionEventType::End, Pair.Bodies.first, Pair.Bodies.second, bSensor, {}});
				Touches.erase(Found);
			}
		}
		return Events;
	}

private:
	using FBodyPair = std::pair<uint32, uint32>;

	struct FContact
	{
		/** The body of the character that ran into the other body, or invalid if the simulation found the contact. */
		JPH::BodyID Character;
		JPH::SubShapeIDPair Parts;

		bool operator<(const FContact& Other) const
		{
			return Character != Other.Character ? Character < Other.Character : Parts < Other.Parts;
		}
	};

	struct FContactChange
	{
		FContact Contact;
		bool bAdded;
		/** Only known, and only needed, for added contacts. */
		bool bSensor;
		/** Only known for added contacts of bodies that did not touch before. */
		FImpact Impact;
	};

	/** The contacts between two bodies; none while they rest. */
	struct FTouch
	{
		std::set<FContact> Contacts;
		bool bSensor = false;
	};

	/** Jolt knows one friction and one restitution for each body, and each part has its own. */
	void CombineMaterials(const JPH::Body& A,
						  const JPH::Body& B,
						  const JPH::ContactManifold& Manifold,
						  JPH::ContactSettings& Settings) const
	{
		const FPart* PartA = Facts.FindPart(A, Manifold.mSubShapeID1);
		const FPart* PartB = Facts.FindPart(B, Manifold.mSubShapeID2);
		if (PartA == nullptr && PartB == nullptr)
		{
			return;
		}
		// As Jolt combines those of bodies.
		Settings.mCombinedFriction = std::sqrt((PartA != nullptr ? PartA->Friction : A.GetFriction()) *
											   (PartB != nullptr ? PartB->Friction : B.GetFriction()));
		Settings.mCombinedRestitution = std::max(PartA != nullptr ? PartA->Restitution : A.GetRestitution(),
												 PartB != nullptr ? PartB->Restitution : B.GetRestitution());
	}

	FImpact MeasureImpact(const JPH::Body& A,
						  const JPH::Body& B,
						  const JPH::ContactManifold& Manifold,
						  const JPH::ContactSettings& Settings,
						  bool bSensor) const;

	std::mutex Mutex;
	std::vector<FContactChange> Changes;
	/** Every pair of bodies that touches now. */
	std::map<FBodyPair, FTouch> Touches;
	/** The ones among them that are at rest, so that Jolt reports no contacts for them. */
	std::set<FBodyPair> Resting;
	/** The ones that were, until this step. */
	std::vector<FBodyPair> Woken;
};

glm::vec3 GetVelocityAt(const JPH::Body& Body, JPH::RVec3Arg Position)
{
	// The bodies of characters are put where the characters are, so they have no velocity themselves.
	return Body.GetUserData() != 0 ? reinterpret_cast<const FCharacter*>(Body.GetUserData())->GetVelocity()
								   : ToGlm(Body.GetPointVelocity(Position));
}

FImpact FContactListener::MeasureImpact(const JPH::Body& A,
										const JPH::Body& B,
										const JPH::ContactManifold& Manifold,
										const JPH::ContactSettings& Settings,
										bool bSensor) const
{
	FImpact Impact;
	const FPart* PartA = Facts.FindPart(A, Manifold.mSubShapeID1);
	const FPart* PartB = Facts.FindPart(B, Manifold.mSubShapeID2);
	Impact.ColliderA = PartA != nullptr ? PartA->Entity : NullEntity;
	Impact.ColliderB = PartB != nullptr ? PartB->Entity : NullEntity;
	JPH::Vec3 Middle = JPH::Vec3::sZero();
	for (const JPH::Vec3& Point : Manifold.mRelativeContactPointsOn1)
	{
		Middle += Point;
	}
	const JPH::RVec3 Position =
		Manifold.mBaseOffset + Middle / static_cast<float>(Manifold.mRelativeContactPointsOn1.size());
	Impact.Position = ToGlm(JPH::Vec3(Position));
	Impact.Normal = -ToGlm(Manifold.mWorldSpaceNormal);
	Impact.Speed = std::max(glm::dot(GetVelocityAt(B, Position) - GetVelocityAt(A, Position), Impact.Normal), 0.0f);
	if (!bSensor && (A.IsDynamic() || B.IsDynamic()))
	{
		JPH::CollisionEstimationResult Response;
		JPH::EstimateCollisionResponse(
			A, B, Manifold, Response, Settings.mCombinedFriction, Settings.mCombinedRestitution, 1.0f, 4);
		for (const JPH::CollisionEstimationResult::Impulse& Impulse : Response.mImpulses)
		{
			Impact.Impulse += Impulse.mContactImpulse;
		}
	}
	return Impact;
}

/**
 * Lets bodies collide when each has a layer the other collides with. A body's layers are its collision group's id and
 * the ones it collides with the sub group's, so they can change while the body lives.
 */
class FLayerFilter final : public JPH::GroupFilter
{
public:
	bool CanCollide(const JPH::CollisionGroup& A, const JPH::CollisionGroup& B) const override
	{
		return (A.GetGroupID() & B.GetSubGroupID()) != 0 && (B.GetGroupID() & A.GetSubGroupID()) != 0;
	}
};

bool IsInLayers(const JPH::Body& Body, uint32 Layers)
{
	return (Body.GetCollisionGroup().GetGroupID() & Layers) != 0;
}

/** For raycasts: the solid bodies in some layers, but for (optionally) one and those that go along with it. */
class FRaycastFilter final : public JPH::BodyFilter
{
public:
	FRaycastFilter(const FBodyFacts& InFacts, JPH::BodyID InIgnored, uint32 InLayers)
		: Facts(InFacts), Ignored(InIgnored), Layers(InLayers)
	{
	}

	bool ShouldCollideLocked(const JPH::Body& Body) const override
	{
		return !Body.IsSensor() && Body.GetID() != Ignored && IsInLayers(Body, Layers) &&
			   !Facts.AreFamily(Ignored, Body.GetID());
	}

private:
	const FBodyFacts& Facts;
	JPH::BodyID Ignored;
	uint32 Layers;
};

/** For overlaps: the bodies in some layers, triggers included. */
class FOverlapFilter final : public JPH::BodyFilter
{
public:
	explicit FOverlapFilter(uint32 InLayers) : Layers(InLayers) {}

	bool ShouldCollideLocked(const JPH::Body& Body) const override { return IsInLayers(Body, Layers); }

private:
	uint32 Layers;
};

/** For a character: the bodies it runs into. Its own body notices triggers. */
class FCharacterFilter final : public JPH::BodyFilter
{
public:
	FCharacterFilter(const JPH::PhysicsSystem& System,
					 const FJointSet& InJoints,
					 const FBodyFacts& InFacts,
					 JPH::BodyID InCharacter)
		: Joints(InJoints), Facts(InFacts), Character(InCharacter)
	{
		const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Character);
		if (Lock.Succeeded())
		{
			Group = Lock.GetBody().GetCollisionGroup();
			bTrigger = Lock.GetBody().IsSensor();
		}
	}

	bool ShouldCollideLocked(const JPH::Body& Body) const override
	{
		return !bTrigger && !Body.IsSensor() && Body.GetID() != Character &&
			   Group.CanCollide(Body.GetCollisionGroup()) && !Joints.ShouldIgnoreContacts(Character, Body.GetID()) &&
			   !Facts.AreFamily(Character, Body.GetID());
	}

private:
	const FJointSet& Joints;
	const FBodyFacts& Facts;
	JPH::BodyID Character;
	JPH::CollisionGroup Group;
	bool bTrigger = true;
};

/** What the scene says about one of several colliders of a body. */
struct FPartState
{
	FEntity Entity;
	FColliderSettings Collider;
	/** Where it is in the space of the body, in metres. */
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};
};

/** What the scene says about one body. */
struct FBodyState
{
	/** Whether an FCharacterComponent moves it. To the rest of the world a character is a kinematic body. */
	bool bCharacter = false;
	FRigidBodyComponent Body;
	/**
	 * Its entity's own collider, or the one of its first part. Its MeshId is the mesh the shape is made from, wherever
	 * it was named, and invalid for shapes without one.
	 */
	FColliderSettings Collider;
	/** All its colliders, if those of other entities are among them, and none if Collider is the only one. */
	std::vector<FPartState> Parts;
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};
};

/** What the world last applied to a body, used to detect edits made to the components since. */
struct FBodyRecord
{
	JPH::BodyID Id;
	/** What moves the body, and owns it, if it is a character's. */
	std::unique_ptr<FCharacter> Character;
	FRigidBodyComponent Settings;
	FColliderSettings Collider;
	std::vector<FPartState> Parts;
	glm::vec3 Scale{1.0f};
	/** World transform both the scene and the body agreed on at the end of the last step. */
	glm::vec3 LastPosition{0.0f};
	glm::quat LastRotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 LastLinearVelocity{0.0f};
	glm::vec3 LastAngularVelocity{0.0f};
	/** A kinematic body was given a velocity by MoveKinematic and must be stopped once the edits end. */
	bool bKinematicMoving = false;
};

bool SameShape(const FColliderSettings& A, const FColliderSettings& B)
{
	return A.Shape == B.Shape && A.HalfExtents == B.HalfExtents && A.MeshId == B.MeshId && A.Landscape == B.Landscape &&
		   A.Offset == B.Offset && A.bIsTrigger == B.bIsTrigger;
}

bool SameParts(const std::vector<FPartState>& A, const std::vector<FPartState>& B)
{
	return std::equal(A.begin(),
					  A.end(),
					  B.begin(),
					  B.end(),
					  [](const FPartState& PartA, const FPartState& PartB)
					  {
						  return PartA.Entity == PartB.Entity && SameShape(PartA.Collider, PartB.Collider) &&
								 NearlyEqual(PartA.Position, PartB.Position, 1e-4f) &&
								 NearlyEqual(PartA.Rotation, PartB.Rotation) &&
								 NearlyEqual(PartA.Scale, PartB.Scale, 1e-4f);
					  });
}

std::vector<FPartState> FirstOf(const std::vector<FPartState>& Parts)
{
	return std::vector<FPartState>(Parts.begin(), Parts.begin() + (Parts.empty() ? 0 : 1));
}

/** An entity that has a body in the next step. */
struct FBodyEntity
{
	FEntity Entity;
	/** The entity whose body it goes along with (EColliderRole::Follower), or null. */
	FEntity Leader;
	/** Entities below it whose colliders are parts of its body. */
	std::vector<FEntity> Parts;
};

FPartState
ReadPart(const FScene& Scene, const FColliderShapes& Shapes, FEntity Entity, FEntity Body, const glm::vec3& BodyScale)
{
	const FRegistry& Registry = Scene.GetRegistry();
	FPartState Part;
	Part.Entity = Entity;
	Part.Collider = Shapes.Read(Registry, Entity);
	// Not by way of the world, where numbers are large and less exact, or parts far from its middle would tremble.
	glm::mat4 ToBody(1.0f);
	for (FEntity Current = Entity; Current != Body; Current = Scene.GetParent(Current))
	{
		ToBody = Registry.GetComponent<FTransformComponent>(Current).GetLocalMatrix() * ToBody;
	}
	DecomposeMatrix(glm::scale(glm::mat4(1.0f), BodyScale) * ToBody,
					Registry.GetComponent<FTransformComponent>(Entity).Scale,
					Part.Position,
					Part.Rotation,
					Part.Scale);
	return Part;
}

FBodyState ReadBodyState(const FScene& Scene, const FColliderShapes& Shapes, const FBodyEntity& Source)
{
	const FEntity Entity = Source.Entity;
	const FRegistry& Registry = Scene.GetRegistry();
	FBodyState State;
	State.bCharacter = Registry.HasComponent<FCharacterComponent>(Entity);
	if (State.bCharacter)
	{
		State.Body.Type = EBodyType::Kinematic;
	}
	else if (const FRigidBodyComponent* Body = Registry.FindComponent<FRigidBodyComponent>(Entity))
	{
		State.Body = *Body;
	}
	else
	{
		State.Body.Type = Source.Leader.IsNull() ? EBodyType::Static : EBodyType::Kinematic;
	}
	DecomposeMatrix(Scene.GetWorldMatrix(Entity),
					Registry.GetComponent<FTransformComponent>(Entity).Scale,
					State.Position,
					State.Rotation,
					State.Scale);
	const bool bOwnCollider = Registry.HasComponent<FColliderComponent>(Entity);
	if (!Source.Parts.empty())
	{
		State.Parts.reserve(Source.Parts.size() + 1);
		if (bOwnCollider)
		{
			State.Parts.push_back(ReadPart(Scene, Shapes, Entity, Entity, State.Scale));
		}
		for (const FEntity Part : Source.Parts)
		{
			State.Parts.push_back(ReadPart(Scene, Shapes, Part, Entity, State.Scale));
		}
	}
	State.Collider = bOwnCollider ? Shapes.Read(Registry, Entity) : State.Parts.front().Collider;
	return State;
}

} // namespace

namespace
{
/** What a body is made of. */
struct FBodyShape
{
	JPH::ShapeRefC Whole;
	/** The first collider alone, which is the one that a character walks with. */
	JPH::ShapeRefC First;
	/** The parts of Whole, if the body has colliders of other entities. */
	std::vector<FPart> Parts;
};
} // namespace

struct FPhysicsWorld::FImpl
{
	explicit FImpl(const FPhysicsWorldDesc& InDesc) : Desc(InDesc), Shapes(InDesc.Meshes, InDesc.Landscapes) {}

	/** First, because all that is Jolt's has to go before its globals do. */
	const FJoltLease Jolt;
	FPhysicsWorldDesc Desc;
	FBroadPhaseLayerInterface BroadPhaseLayerInterface;
	FObjectVsBroadPhaseLayerFilter ObjectVsBroadPhaseFilter;
	FObjectLayerPairFilter ObjectLayerPairFilter;
	const JPH::Ref<FLayerFilter> LayerFilter = new FLayerFilter();
	JPH::PhysicsSystem System;
	std::unique_ptr<JPH::TempAllocatorImpl> TempAllocator;
	std::unique_ptr<JPH::JobSystem> Jobs;
	FContactListener Listener;

	std::unordered_map<FEntity, FBodyRecord> Bodies;
	/** After Bodies, because it lets go of them when it is destroyed, and characters take theirs with them. */
	FJointSet Joints{System};
	std::unordered_map<uint32, FEntity> BodyToEntity;
	/** Bodies destroyed this step: Jolt still reports their contact removals during the next update. */
	std::unordered_map<uint32, FEntity> Retired;
	/** Entities whose shape could not be made, as they were: tried again, and reported again, once that changes. */
	std::unordered_map<FEntity, FBodyState> Shapeless;
	/** The shapes of colliders, made with Desc.Meshes and Desc.Landscapes. */
	FColliderShapes Shapes;

	/** Static bodies that are new where they are. Sleeping bodies there have to notice them. */
	std::vector<JPH::BodyID> Arrived;

	JPH::BodyInterface& GetBodyInterface() { return System.GetBodyInterface(); }

	JPH::CollisionGroup MakeCollisionGroup(const FColliderComponent& Collider) const
	{
		return JPH::CollisionGroup(LayerFilter, Collider.Layers, Collider.CollidesWith);
	}

	/**
	 * Wakes the bodies at and around a body. Jolt lets bodies at rest sleep, and they do not notice by themselves when
	 * what they lie on goes away or stops colliding: they would hang in the air.
	 */
	void WakeAround(JPH::BodyID Id);

	/**
	 * The shape of an entity's body, or nullopt, which is logged and noted in Shapeless. Name is the entity's, for
	 * messages.
	 */
	std::optional<FBodyShape>
	CreateBodyShape(const FScene& Scene, FEntity Entity, const std::string& Name, const FBodyState& State);
	JPH::BodyID CreateRigidBody(const JPH::Shape& Shape, const FBodyState& State);
	std::unique_ptr<FCharacter> CreateCharacter(const FBodyShape& Shape, const FBodyState& State);
	bool CreateBody(const FScene& Scene, FEntity Entity, const std::string& Name, const FBodyState& State);
	void DestroyBody(FEntity Entity);
	/**
	 * Makes, changes and destroys bodies and joints so that they match the scene, which is going to move on by
	 * DeltaSeconds. Returns the characters.
	 */
	std::vector<FEntity> SyncBodies(FScene& Scene, float DeltaSeconds);
	void SyncBody(const FScene& Scene,
				  FEntity Entity,
				  const std::string& Name,
				  FBodyRecord& Record,
				  const FBodyState& State,
				  float DeltaSeconds);
	/** Notes the parts of a body for the step's callbacks. */
	void SetParts(JPH::BodyID Body, std::vector<FPart> Parts);
	/** Takes over the frictions and restitutions of a body's parts. */
	void SyncMaterials(JPH::BodyID Body, const FBodyState& State);
	/** Finds all entities that have a body, characters first. */
	static std::vector<FBodyEntity> FindBodies(const FScene& Scene);
	/** To be called before the simulation step, and WriteBackCharacter after it. */
	void MoveCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds);
	void OnCharacterTouch(const FCharacterTouch& Touch);
	void WriteBackCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds);
	FEntity ResolveBody(uint32 BodyKey) const;
};

void FPhysicsWorld::FImpl::WakeAround(JPH::BodyID Id)
{
	JPH::AABox Bounds;
	{
		const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Id);
		if (!Lock.Succeeded())
		{
			return;
		}
		Bounds = Lock.GetBody().GetWorldSpaceBounds();
	}
	// Bodies come to rest a little away from each other.
	Bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
	GetBodyInterface().ActivateBodiesInAABox(Bounds, {}, {});
}

std::optional<FBodyShape> FPhysicsWorld::FImpl::CreateBodyShape(const FScene& Scene,
																FEntity Entity,
																const std::string& Name,
																const FBodyState& State)
{
	FBodyShape Shape;
	std::string Error;
	const auto CreateShape =
		[&](FColliderSettings Collider, const std::string& ColliderName, const glm::vec3& Scale) -> JPH::ShapeRefC
	{
		if (Collider.Landscape != nullptr && (State.bCharacter || State.Body.Type != EBodyType::Static))
		{
			Error = "the ground of a landscape can only be a body that does not move";
			return nullptr;
		}
		if (Collider.Shape == EColliderShape::Mesh && (State.bCharacter || State.Body.Type == EBodyType::Dynamic))
		{
			PP_LOG(Physics,
				   Warning,
				   "'%s' is %s, and Mesh colliders are for static and kinematic bodies: it gets the mesh's convex hull",
				   ColliderName.c_str(),
				   State.bCharacter ? "a character" : "dynamic");
			Collider.Shape = EColliderShape::ConvexHull;
		}
		return Shapes.Create(Collider, Scale, Error);
	};
	if (State.Parts.empty())
	{
		Shape.Whole = CreateShape(State.Collider, Name, State.Scale);
		Shape.First = Shape.Whole;
	}
	else
	{
		JPH::StaticCompoundShapeSettings Compound;
		for (const FPartState& Part : State.Parts)
		{
			const std::string& PartName = Scene.GetRegistry().GetComponent<FNameComponent>(Part.Entity).Name;
			if (const JPH::ShapeRefC PartShape = CreateShape(Part.Collider, PartName, Part.Scale))
			{
				Compound.AddShape(ToJolt(Part.Position), ToJolt(Part.Rotation), PartShape);
				Shape.Parts.push_back({Part.Entity, Part.Collider.Friction, Part.Collider.Restitution});
				if (Shape.First == nullptr)
				{
					// Of a single part it makes that part, moved to its place.
					Shape.First = Compound.Create().Get();
					Compound.ClearCachedResult();
				}
			}
			else
			{
				PP_LOG(Physics,
					   Warning,
					   "The collider of '%s' is left out of the body of '%s': %s",
					   PartName.c_str(),
					   Name.c_str(),
					   Error.c_str());
			}
		}
		const JPH::ShapeSettings::ShapeResult Result = Compound.Create();
		if (Result.IsValid())
		{
			Shape.Whole = Result.Get();
		}
		else
		{
			Error = Shape.Parts.empty() ? "none of its colliders has a shape" : Result.GetError().c_str();
		}
	}
	if (Shape.Whole == nullptr)
	{
		PP_LOG(Physics, Warning, "'%s' has no physics body: %s", Name.c_str(), Error.c_str());
		Shapeless[Entity] = State;
		return std::nullopt;
	}
	Shapeless.erase(Entity);
	return Shape;
}

void FPhysicsWorld::FImpl::SetParts(JPH::BodyID Body, std::vector<FPart> Parts)
{
	const uint32 Key = Body.GetIndexAndSequenceNumber();
	if (Parts.empty())
	{
		Listener.Facts.Parts.erase(Key);
	}
	else
	{
		Listener.Facts.Parts[Key] = std::move(Parts);
	}
}

void FPhysicsWorld::FImpl::SyncMaterials(JPH::BodyID Body, const FBodyState& State)
{
	const auto Found = Listener.Facts.Parts.find(Body.GetIndexAndSequenceNumber());
	if (Found == Listener.Facts.Parts.end())
	{
		return;
	}
	// Some of the state's may have been left out, and the rest are in the same order.
	auto Part = Found->second.begin();
	for (const FPartState& Each : State.Parts)
	{
		if (Part != Found->second.end() && Part->Entity == Each.Entity)
		{
			Part->Friction = Each.Collider.Friction;
			Part->Restitution = Each.Collider.Restitution;
			++Part;
		}
	}
}

JPH::BodyID FPhysicsWorld::FImpl::CreateRigidBody(const JPH::Shape& Shape, const FBodyState& State)
{
	const FRigidBodyComponent& Body = State.Body;
	JPH::EMotionType MotionType = JPH::EMotionType::Static;
	switch (Body.Type)
	{
		case EBodyType::Static:
			MotionType = JPH::EMotionType::Static;
			break;
		case EBodyType::Kinematic:
			MotionType = JPH::EMotionType::Kinematic;
			break;
		case EBodyType::Dynamic:
			MotionType = JPH::EMotionType::Dynamic;
			break;
	}

	const FColliderComponent& Collider = State.Collider;
	JPH::BodyCreationSettings Settings(&Shape,
									   ToJolt(State.Position),
									   ToJolt(State.Rotation),
									   MotionType,
									   Body.Type == EBodyType::Static ? ObjectLayers::NonMoving : ObjectLayers::Moving);
	Settings.mFriction = Collider.Friction;
	Settings.mRestitution = Collider.Restitution;
	Settings.mIsSensor = Collider.bIsTrigger;
	// What rolls or slides over triangles would bump into the edges between them, though they lie in one plane.
	const auto IsMesh = [](const FPartState& Part) { return Part.Collider.Shape == EColliderShape::Mesh; };
	Settings.mEnhancedInternalEdgeRemoval =
		Collider.Shape == EColliderShape::Mesh || std::any_of(State.Parts.begin(), State.Parts.end(), IsMesh);
	Settings.mCollisionGroup = MakeCollisionGroup(Collider);
	Settings.mLinearDamping = Body.LinearDamping;
	Settings.mAngularDamping = Body.AngularDamping;
	Settings.mGravityFactor = Body.GravityScale;
	if (Body.Type == EBodyType::Dynamic)
	{
		// Bodies that move by most of their size in a step are swept along their way. Otherwise they could pass through
		// what is thinner than that, such as the surface of a mesh.
		Settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
		Settings.mLinearVelocity = ToJolt(Body.LinearVelocity);
		Settings.mAngularVelocity = ToJolt(Body.AngularVelocity);
		Settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
		Settings.mMassPropertiesOverride.mMass = std::max(Body.Mass, 1e-3f);
		if (Body.bLockRotation)
		{
			Settings.mAllowedDOFs =
				JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ;
		}
	}
	else if (Body.Type == EBodyType::Kinematic)
	{
		// Nothing pushes a kinematic body, but Jolt asks for a mass, which triangles do not have.
		Settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
		Settings.mMassPropertiesOverride.SetMassAndInertiaOfSolidBox(JPH::Vec3::sReplicate(1.0f), 1.0f);
	}

	return GetBodyInterface().CreateAndAddBody(
		Settings, Body.Type == EBodyType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
}

std::unique_ptr<FCharacter> FPhysicsWorld::FImpl::CreateCharacter(const FBodyShape& Shape, const FBodyState& State)
{
	std::unique_ptr<FCharacter> Character =
		std::make_unique<FCharacter>(System,
									 *Shape.First,
									 *Shape.Whole,
									 State.Position,
									 State.Rotation,
									 ObjectLayers::Moving,
									 [this](const FCharacterTouch& Touch) { OnCharacterTouch(Touch); });
	const JPH::BodyLockWrite Lock(System.GetBodyLockInterface(), Character->GetBody());
	if (Lock.Succeeded())
	{
		const FColliderComponent& Collider = State.Collider;
		Lock.GetBody().SetFriction(Collider.Friction);
		Lock.GetBody().SetRestitution(Collider.Restitution);
		Lock.GetBody().SetIsSensor(Collider.bIsTrigger);
		Lock.GetBody().SetCollisionGroup(MakeCollisionGroup(Collider));
	}
	return Character;
}

void FPhysicsWorld::FImpl::OnCharacterTouch(const FCharacterTouch& Touch)
{
	if (!Touch.bTouches)
	{
		Listener.OnCharacterTouch(Touch.Character, Touch.Other, Touch.Part, nullptr);
		return;
	}
	FImpact Impact;
	Impact.Position = Touch.Position;
	Impact.Normal = Touch.Normal;
	Impact.Speed = Touch.Speed;
	Impact.Impulse = Touch.Impulse;
	const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Touch.Other);
	if (Lock.Succeeded())
	{
		const FPart* Part = Listener.Facts.FindPart(Lock.GetBody(), Touch.Part);
		Impact.ColliderB = Part != nullptr ? Part->Entity : NullEntity;
	}
	Listener.OnCharacterTouch(Touch.Character, Touch.Other, Touch.Part, &Impact);
}

bool FPhysicsWorld::FImpl::CreateBody(const FScene& Scene,
									  FEntity Entity,
									  const std::string& Name,
									  const FBodyState& State)
{
	std::optional<FBodyShape> Shape = CreateBodyShape(Scene, Entity, Name, State);
	if (!Shape)
	{
		return false;
	}
	FBodyRecord Record;
	if (State.bCharacter)
	{
		Record.Character = CreateCharacter(*Shape, State);
		Record.Id = Record.Character->GetBody();
	}
	else
	{
		Record.Id = CreateRigidBody(*Shape->Whole, State);
	}
	const JPH::BodyID Id = Record.Id;
	if (Id.IsInvalid())
	{
		PP_LOG(Physics, Error, "Out of physics bodies (limit %u)", Desc.MaxBodies);
		return false;
	}

	const FRigidBodyComponent& Body = State.Body;
	Record.Settings = Body;
	Record.Collider = State.Collider;
	Record.Parts = State.Parts;
	Record.Scale = State.Scale;
	Record.LastPosition = State.Position;
	Record.LastRotation = State.Rotation;
	Record.LastLinearVelocity = Body.LinearVelocity;
	Record.LastAngularVelocity = Body.AngularVelocity;
	Bodies[Entity] = std::move(Record);
	if (Body.Type == EBodyType::Static)
	{
		Arrived.push_back(Id);
	}
	BodyToEntity[Id.GetIndexAndSequenceNumber()] = Entity;
	SetParts(Id, std::move(Shape->Parts));
	return true;
}

void FPhysicsWorld::FImpl::DestroyBody(FEntity Entity)
{
	const auto Found = Bodies.find(Entity);
	if (Found == Bodies.end())
	{
		return;
	}
	const JPH::BodyID Id = Found->second.Id;
	Joints.ReleaseBody(Id);
	WakeAround(Id);
	if (Found->second.Character != nullptr)
	{
		Listener.OnCharacterGone(Id);
	}
	else
	{
		JPH::BodyInterface& Interface = GetBodyInterface();
		Interface.RemoveBody(Id);
		Interface.DestroyBody(Id);
	}
	SetParts(Id, {});
	Retired[Id.GetIndexAndSequenceNumber()] = Entity;
	BodyToEntity.erase(Id.GetIndexAndSequenceNumber());
	Bodies.erase(Found);
}

void FPhysicsWorld::FImpl::SyncBody(const FScene& Scene,
									FEntity Entity,
									const std::string& Name,
									FBodyRecord& Record,
									const FBodyState& State,
									float DeltaSeconds)
{
	const auto& [bCharacter, Body, Collider, Parts, Position, Rotation, Scale] = State;
	const bool bReshape = !SameShape(Record.Collider, Collider) || !NearlyEqual(Record.Scale, Scale, 1e-4f) ||
						  !SameParts(Record.Parts, Parts);
	// A character changes its shape while it goes on, to crouch.
	const bool bRebuild = bCharacter != (Record.Character != nullptr) || (bReshape && !bCharacter) ||
						  Record.Collider.bIsTrigger != Collider.bIsTrigger || Record.Settings.Type != Body.Type ||
						  Record.Settings.Mass != Body.Mass || Record.Settings.bLockRotation != Body.bLockRotation;
	if (bRebuild)
	{
		DestroyBody(Entity);
		CreateBody(Scene, Entity, Name, State);
		return;
	}
	if (bReshape)
	{
		std::optional<FBodyShape> Shape = CreateBodyShape(Scene, Entity, Name, State);
		if (!Shape)
		{
			DestroyBody(Entity);
			return;
		}
		// The parts besides the first are only its body's, such as a shield that is raised.
		const bool bSameFirst = SameShape(Record.Collider, Collider) && NearlyEqual(Record.Scale, Scale, 1e-4f) &&
								SameParts(FirstOf(Record.Parts), FirstOf(Parts));
		if (!bSameFirst)
		{
			Record.Character->SetShape(*Shape->First, *TempAllocator);
		}
		Record.Character->SetBodyShape(*Shape->Whole);
		Record.Scale = Scale;
		Record.Parts = Parts;
		SetParts(Record.Id, std::move(Shape->Parts));
	}

	JPH::BodyInterface& Interface = GetBodyInterface();
	const JPH::BodyID Id = Record.Id;

	if (Record.Collider.Friction != Collider.Friction)
	{
		Interface.SetFriction(Id, Collider.Friction);
	}
	if (Record.Collider.Restitution != Collider.Restitution)
	{
		Interface.SetRestitution(Id, Collider.Restitution);
	}
	SyncMaterials(Id, State);
	if (Record.Collider.Layers != Collider.Layers || Record.Collider.CollidesWith != Collider.CollidesWith)
	{
		Interface.SetCollisionGroup(Id, MakeCollisionGroup(Collider));
		WakeAround(Id);
	}
	if (Body.Type == EBodyType::Dynamic)
	{
		if (Record.Settings.GravityScale != Body.GravityScale)
		{
			Interface.SetGravityFactor(Id, Body.GravityScale);
			Interface.ActivateBody(Id);
		}
		if (Record.Settings.LinearDamping != Body.LinearDamping ||
			Record.Settings.AngularDamping != Body.AngularDamping)
		{
			JPH::BodyLockWrite Lock(System.GetBodyLockInterface(), Id);
			if (Lock.Succeeded() && Lock.GetBody().GetMotionProperties() != nullptr)
			{
				Lock.GetBody().GetMotionProperties()->SetLinearDamping(Body.LinearDamping);
				Lock.GetBody().GetMotionProperties()->SetAngularDamping(Body.AngularDamping);
			}
		}
	}
	Record.Settings = Body;
	Record.Collider = Collider;

	// Velocities assigned by gameplay since the last write back replace the simulated ones.
	if (Body.Type == EBodyType::Dynamic)
	{
		if (Body.LinearVelocity != Record.LastLinearVelocity)
		{
			Interface.SetLinearVelocity(Id, ToJolt(Body.LinearVelocity));
			Record.LastLinearVelocity = Body.LinearVelocity;
		}
		if (Body.AngularVelocity != Record.LastAngularVelocity)
		{
			Interface.SetAngularVelocity(Id, ToJolt(Body.AngularVelocity));
			Record.LastAngularVelocity = Body.AngularVelocity;
		}
	}

	// A transform edited from outside the simulation: teleport, or drive a kinematic body so it carries others.
	const bool bMoved = !NearlyEqual(Position, Record.LastPosition, 1e-4f);
	if (bMoved || !NearlyEqual(Rotation, Record.LastRotation))
	{
		if (Record.Character != nullptr)
		{
			Record.Character->SetRotation(Rotation);
			if (bMoved)
			{
				WakeAround(Id);
				Record.Character->Teleport(Position);
			}
		}
		else if (Body.Type == EBodyType::Kinematic && DeltaSeconds > 0.0f)
		{
			Interface.MoveKinematic(Id, ToJolt(Position), ToJolt(Rotation), DeltaSeconds);
			Record.bKinematicMoving = true;
		}
		else
		{
			WakeAround(Id);
			Interface.SetPositionAndRotation(Id,
											 ToJolt(Position),
											 ToJolt(Rotation),
											 Body.Type == EBodyType::Static ? JPH::EActivation::DontActivate
																			: JPH::EActivation::Activate);
			if (Body.Type == EBodyType::Static)
			{
				Arrived.push_back(Id);
			}
		}
		Record.LastPosition = Position;
		Record.LastRotation = Rotation;
	}
	else if (Record.bKinematicMoving)
	{
		// MoveKinematic leaves the body with a velocity; without new edits it must stand still where it is.
		Interface.SetLinearAndAngularVelocity(Id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
		Record.bKinematicMoving = false;
	}
}

void FPhysicsWorld::FImpl::MoveCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds)
{
	FCharacterComponent& Component = Scene.GetRegistry().GetComponent<FCharacterComponent>(Entity);
	Record.Character->Move(Component,
						   ToGlm(System.GetGravity()),
						   DeltaSeconds,
						   FCharacterFilter(System, Joints, Listener.Facts, Record.Id),
						   *TempAllocator);
	const JPH::BodyID Ground = Record.Character->GetGroundBody();
	Component.Ground = Ground.IsInvalid() ? NullEntity : ResolveBody(Ground.GetIndexAndSequenceNumber());
}

void FPhysicsWorld::FImpl::WriteBackCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds)
{
	Record.Character->Settle(DeltaSeconds, FCharacterFilter(System, Joints, Listener.Facts, Record.Id), *TempAllocator);

	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = Record.Character->GetPosition();
	if (!Scene.GetParent(Entity).IsNull())
	{
		Transform.Position =
			glm::vec3(glm::inverse(Scene.GetParentMatrix(Entity)) * glm::vec4(Transform.Position, 1.0f));
	}
	Record.LastPosition = glm::vec3(Scene.GetWorldMatrix(Entity)[3]);
}

std::vector<FBodyEntity> FPhysicsWorld::FImpl::FindBodies(const FScene& Scene)
{
	const FRegistry& Registry = Scene.GetRegistry();
	std::vector<FBodyEntity> Characters;
	std::vector<FBodyEntity> Others;
	// The bodies that are made of more than their entity's own collider.
	std::unordered_map<FEntity, std::vector<FEntity>> Parts;
	Registry.ForEach<FColliderComponent>(
		[&](FEntity Entity, const FColliderComponent&)
		{
			switch (GetColliderRole(Scene, Entity))
			{
				case EColliderRole::OwnBody:
					(Registry.HasComponent<FCharacterComponent>(Entity) ? Characters : Others)
						.push_back({Entity, NullEntity, {}});
					break;
				case EColliderRole::PartOfBody:
					Parts[FindBodyAbove(Scene, Entity)].push_back(Entity);
					break;
				case EColliderRole::Follower:
					Others.push_back({Entity, FindBodyAbove(Scene, Entity), {}});
					break;
			}
		});
	const auto TakeParts = [&Parts](std::vector<FBodyEntity>& Bodies)
	{
		for (FBodyEntity& Body : Bodies)
		{
			if (const auto Found = Parts.find(Body.Entity); Found != Parts.end())
			{
				Body.Parts = std::move(Found->second);
				Parts.erase(Found);
			}
		}
	};
	if (!Parts.empty())
	{
		TakeParts(Characters);
		TakeParts(Others);
	}
	// What is left belongs to entities without a collider of their own.
	for (auto& [Entity, Colliders] : Parts)
	{
		(Registry.HasComponent<FCharacterComponent>(Entity) ? Characters : Others)
			.push_back({Entity, NullEntity, std::move(Colliders)});
	}
	Characters.insert(Characters.end(), std::make_move_iterator(Others.begin()), std::make_move_iterator(Others.end()));
	for (FBodyEntity& Body : Characters)
	{
		// The registry's order changes when components come and go, which should not make the body anew.
		std::sort(Body.Parts.begin(),
				  Body.Parts.end(),
				  [](FEntity A, FEntity B)
				  { return std::tie(A.Index, A.Generation) < std::tie(B.Index, B.Generation); });
	}
	return Characters;
}

FEntity FPhysicsWorld::FImpl::ResolveBody(uint32 BodyKey) const
{
	if (const auto Found = BodyToEntity.find(BodyKey); Found != BodyToEntity.end())
	{
		return Found->second;
	}
	if (const auto Found = Retired.find(BodyKey); Found != Retired.end())
	{
		return Found->second;
	}
	return NullEntity;
}

// ---------------------------------------------------------------------------------------------------------------

FPhysicsWorld::FPhysicsWorld() = default;

FPhysicsWorld::~FPhysicsWorld() = default;

std::unique_ptr<FPhysicsWorld> FPhysicsWorld::Create(const FPhysicsWorldDesc& Desc)
{
	std::unique_ptr<FPhysicsWorld> World(new FPhysicsWorld());
	World->Impl = std::make_unique<FImpl>(Desc);
	FImpl& Impl = *World->Impl;

	Impl.TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(16u * 1024u * 1024u);
	if (Desc.NumWorkerThreads == 0)
	{
		Impl.Jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
	}
	else
	{
		Impl.Jobs = std::make_unique<JPH::JobSystemThreadPool>(
			JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(Desc.NumWorkerThreads));
	}

	const JPH::uint MaxBodyPairs = std::max<JPH::uint>(65536u, Desc.MaxBodies * 4u);
	const JPH::uint MaxContacts = std::max<JPH::uint>(10240u, Desc.MaxBodies);
	Impl.System.Init(Desc.MaxBodies,
					 0,
					 MaxBodyPairs,
					 MaxContacts,
					 Impl.BroadPhaseLayerInterface,
					 Impl.ObjectVsBroadPhaseFilter,
					 Impl.ObjectLayerPairFilter);
	Impl.System.SetGravity(ToJolt(Desc.Gravity));
	Impl.Listener.Joints = &Impl.Joints;
	Impl.System.SetContactListener(&Impl.Listener);
	return World;
}

std::vector<FEntity> FPhysicsWorld::FImpl::SyncBodies(FScene& Scene, float DeltaSeconds)
{
	FRegistry& Registry = Scene.GetRegistry();
	const std::vector<FBodyEntity> Active = FindBodies(Scene);
	std::vector<FEntity> Characters;
	{
		std::unordered_set<FEntity> ActiveSet;
		for (const FBodyEntity& Body : Active)
		{
			ActiveSet.insert(Body.Entity);
			if (Registry.HasComponent<FCharacterComponent>(Body.Entity))
			{
				Characters.push_back(Body.Entity);
			}
		}
		std::vector<FEntity> Stale;
		for (const auto& [Entity, Record] : Bodies)
		{
			if (!ActiveSet.contains(Entity))
			{
				Stale.push_back(Entity);
			}
		}
		for (const FEntity Entity : Stale)
		{
			DestroyBody(Entity);
		}
		std::erase_if(Shapeless, [&](const auto& Entry) { return !ActiveSet.contains(Entry.first); });
	}

	uint32 NumCreated = 0;
	for (const FBodyEntity& Source : Active)
	{
		const FEntity Entity = Source.Entity;
		const FBodyState State = ReadBodyState(Scene, Shapes, Source);
		const std::string& Name = Registry.GetComponent<FNameComponent>(Entity).Name;
		if (const auto Found = Bodies.find(Entity); Found != Bodies.end())
		{
			SyncBody(Scene, Entity, Name, Found->second, State, DeltaSeconds);
			continue;
		}
		const auto Failed = Shapeless.find(Entity);
		if (Failed != Shapeless.end() && SameShape(Failed->second.Collider, State.Collider) &&
			SameParts(Failed->second.Parts, State.Parts) && Failed->second.Body.Type == State.Body.Type &&
			Failed->second.bCharacter == State.bCharacter)
		{
			continue;
		}
		if (State.bCharacter && Registry.HasComponent<FRigidBodyComponent>(Entity))
		{
			PP_LOG(Physics, Warning, "'%s' has a Character, so its RigidBody does nothing", Name.c_str());
		}
		NumCreated += CreateBody(Scene, Entity, Name, State) ? 1u : 0u;
	}
	Listener.Facts.Families.clear();
	for (const FBodyEntity& Source : Active)
	{
		if (Source.Leader.IsNull())
		{
			continue;
		}
		for (const FEntity Entity : {Source.Entity, Source.Leader})
		{
			if (const auto Found = Bodies.find(Entity); Found != Bodies.end())
			{
				Listener.Facts.Families[Found->second.Id.GetIndexAndSequenceNumber()] = Source.Leader;
			}
		}
	}
	if (NumCreated >= 64)
	{
		// A burst of new bodies (a scene load) is worth a better broad phase tree.
		System.OptimizeBroadPhase();
	}
	for (const JPH::BodyID Id : Arrived)
	{
		WakeAround(Id);
	}
	Arrived.clear();
	Joints.Sync(Scene,
				[this, &Scene](FEntity Entity) -> std::optional<FJointBody>
				{
					const auto Found = Bodies.find(Entity);
					// What goes along with a body cannot hold anything itself.
					if (Found == Bodies.end() || GetColliderRole(Scene, Entity) == EColliderRole::Follower)
					{
						return std::nullopt;
					}
					const FBodyRecord& Record = Found->second;
					return FJointBody{Record.Id, Record.LastPosition, Record.LastRotation, Record.Scale};
				});
	return Characters;
}

void FPhysicsWorld::Follow(FScene& Scene)
{
	Impl->SyncBodies(Scene, 0.0f);
}

void FPhysicsWorld::Step(FScene& Scene, double DeltaSeconds)
{
	FImpl& I = *Impl;
	CollisionEvents.clear();
	JointBreakEvents.clear();
	++StepCount;
	if (DeltaSeconds <= 0.0)
	{
		return;
	}
	const float Dt = static_cast<float>(DeltaSeconds);
	FRegistry& Registry = Scene.GetRegistry();
	const std::vector<FEntity> Characters = I.SyncBodies(Scene, Dt);

	// ---- Simulate ----
	const FContactListener::FIsAtRest IsAtRest = [&I](uint32 Body)
	{ return I.BodyToEntity.contains(Body) && !I.GetBodyInterface().IsActive(JPH::BodyID(Body)); };
	I.Listener.BeginStep(IsAtRest);
	for (const FEntity Entity : Characters)
	{
		if (const auto Found = I.Bodies.find(Entity); Found != I.Bodies.end())
		{
			I.MoveCharacter(Scene, Entity, Found->second, Dt);
		}
	}
	const int CollisionSteps = std::clamp(static_cast<int>(std::ceil(Dt * 55.0f)), 1, 8);
	const JPH::EPhysicsUpdateError Error = I.System.Update(Dt, CollisionSteps, I.TempAllocator.get(), I.Jobs.get());
	if (Error != JPH::EPhysicsUpdateError::None)
	{
		PP_LOG(Physics,
			   Warning,
			   "Physics update reported an error (0x%x): some bodies or contacts were dropped",
			   static_cast<unsigned>(Error));
	}

	// ---- Write characters and dynamic bodies back into the scene ----
	for (const FEntity Entity : Characters)
	{
		if (const auto Found = I.Bodies.find(Entity); Found != I.Bodies.end())
		{
			I.WriteBackCharacter(Scene, Entity, Found->second, Dt);
		}
	}
	JPH::BodyInterface& Interface = I.GetBodyInterface();
	for (auto& [Entity, Record] : I.Bodies)
	{
		if (Record.Settings.Type != EBodyType::Dynamic)
		{
			continue;
		}
		FRigidBodyComponent& Body = Registry.GetComponent<FRigidBodyComponent>(Entity);
		Record.LastLinearVelocity = ToGlm(Interface.GetLinearVelocity(Record.Id));
		Record.LastAngularVelocity = ToGlm(Interface.GetAngularVelocity(Record.Id));
		Body.LinearVelocity = Record.LastLinearVelocity;
		Body.AngularVelocity = Record.LastAngularVelocity;

		if (!Interface.IsActive(Record.Id))
		{
			continue;
		}
		JPH::RVec3 BodyPosition;
		JPH::Quat BodyRotation;
		Interface.GetPositionAndRotation(Record.Id, BodyPosition, BodyRotation);
		const glm::vec3 WorldPosition = ToGlm(JPH::Vec3(BodyPosition));
		const glm::quat WorldRotation = ToGlm(BodyRotation);

		FTransformComponent& Transform = Registry.GetComponent<FTransformComponent>(Entity);
		if (Scene.GetParent(Entity).IsNull())
		{
			Transform.Position = WorldPosition;
			Transform.Rotation = WorldRotation;
		}
		else
		{
			// Keep the entity's own world scale while converting the simulated pose into the parent's space.
			const glm::mat4 WorldMatrix = glm::translate(glm::mat4(1.0f), WorldPosition) *
										  glm::mat4_cast(WorldRotation) * glm::scale(glm::mat4(1.0f), Record.Scale);
			const glm::mat4 LocalMatrix = glm::inverse(Scene.GetParentMatrix(Entity)) * WorldMatrix;
			glm::vec3 LocalScale;
			DecomposeMatrix(LocalMatrix, Transform.Scale, Transform.Position, Transform.Rotation, LocalScale);
		}

		// Remember what the scene now says so the next step only reacts to genuine outside edits.
		glm::vec3 ReadScale;
		DecomposeMatrix(
			Scene.GetWorldMatrix(Entity), Transform.Scale, Record.LastPosition, Record.LastRotation, ReadScale);
	}

	JointBreakEvents = I.Joints.BreakOverloaded(Scene, Dt / static_cast<float>(CollisionSteps));
	I.Joints.WriteBack(Scene);

	// ---- Collision events ----
	for (const FContactListener::FRawEvent& Raw : I.Listener.TakeEvents(IsAtRest))
	{
		const FEntity A = I.ResolveBody(Raw.BodyA);
		const FEntity B = I.ResolveBody(Raw.BodyB);
		if (A.IsNull() || B.IsNull())
		{
			continue;
		}
		FCollisionEvent Event{Raw.Type, A, B, Raw.bSensor};
		Event.ColliderA = Raw.Impact.ColliderA.IsNull() ? A : Raw.Impact.ColliderA;
		Event.ColliderB = Raw.Impact.ColliderB.IsNull() ? B : Raw.Impact.ColliderB;
		Event.Position = Raw.Impact.Position;
		Event.Normal = Raw.Impact.Normal;
		Event.Speed = Raw.Impact.Speed;
		Event.Impulse = Raw.Impact.Impulse;
		CollisionEvents.push_back(Event);
	}
	I.Retired.clear();
}

bool FPhysicsWorld::Raycast(const glm::vec3& Origin,
							const glm::vec3& Direction,
							float MaxDistance,
							FRaycastHit& OutHit,
							FEntity IgnoreEntity,
							uint32 Layers) const
{
	const float Length = glm::length(Direction);
	if (Length < 1e-8f || MaxDistance <= 0.0f)
	{
		return false;
	}
	JPH::BodyID Ignored;
	if (const auto Found = Impl->Bodies.find(IgnoreEntity); Found != Impl->Bodies.end())
	{
		Ignored = Found->second.Id;
	}

	const glm::vec3 Unit = Direction / Length;
	const JPH::RRayCast Ray(ToJolt(Origin), ToJolt(Unit * MaxDistance));
	const FRaycastFilter Filter(Impl->Listener.Facts, Ignored, Layers);
	// The default settings pass through the back of triangles, as bodies do. The shorter CastRay does not.
	JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> Collector;
	Impl->System.GetNarrowPhaseQuery().CastRay(Ray, JPH::RayCastSettings(), Collector, {}, {}, Filter);
	if (!Collector.HadHit())
	{
		return false;
	}
	const JPH::RayCastResult& Hit = Collector.mHit;

	const auto Found = Impl->BodyToEntity.find(Hit.mBodyID.GetIndexAndSequenceNumber());
	if (Found == Impl->BodyToEntity.end())
	{
		return false;
	}
	const JPH::RVec3 Position = Ray.GetPointOnRay(Hit.mFraction);
	OutHit.Entity = Found->second;
	OutHit.Collider = Found->second;
	OutHit.Position = ToGlm(JPH::Vec3(Position));
	OutHit.Distance = Hit.mFraction * MaxDistance;
	OutHit.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
	JPH::BodyLockRead Lock(Impl->System.GetBodyLockInterface(), Hit.mBodyID);
	if (Lock.Succeeded())
	{
		OutHit.Normal = ToGlm(Lock.GetBody().GetWorldSpaceSurfaceNormal(Hit.mSubShapeID2, Position));
		if (const FPart* Part = Impl->Listener.Facts.FindPart(Lock.GetBody(), Hit.mSubShapeID2))
		{
			OutHit.Collider = Part->Entity;
		}
	}
	return true;
}

std::vector<FEntity> FPhysicsWorld::OverlapSphere(const glm::vec3& Center, float Radius, uint32 Layers) const
{
	std::vector<FEntity> Result;
	if (Radius <= 0.0f)
	{
		return Result;
	}
	const JPH::SphereShape Sphere(Radius);
	JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> Collector;
	Impl->System.GetNarrowPhaseQuery().CollideShape(&Sphere,
													JPH::Vec3::sReplicate(1.0f),
													JPH::RMat44::sTranslation(ToJolt(Center)),
													JPH::CollideShapeSettings(),
													ToJolt(Center),
													Collector,
													{},
													{},
													FOverlapFilter(Layers));
	std::unordered_set<FEntity> Seen;
	for (const JPH::CollideShapeResult& Hit : Collector.mHits)
	{
		const auto Found = Impl->BodyToEntity.find(Hit.mBodyID2.GetIndexAndSequenceNumber());
		if (Found != Impl->BodyToEntity.end() && Seen.insert(Found->second).second)
		{
			Result.push_back(Found->second);
		}
	}
	return Result;
}

bool FPhysicsWorld::AddForce(FEntity Entity, const glm::vec3& Force)
{
	const auto Found = Impl->Bodies.find(Entity);
	if (Found != Impl->Bodies.end() && Found->second.Character != nullptr)
	{
		Found->second.Character->AddForce(Force);
		return true;
	}
	if (Found == Impl->Bodies.end() || Found->second.Settings.Type != EBodyType::Dynamic)
	{
		return false;
	}
	Impl->GetBodyInterface().AddForce(Found->second.Id, ToJolt(Force));
	return true;
}

bool FPhysicsWorld::AddImpulse(FEntity Entity, const glm::vec3& Impulse)
{
	const auto Found = Impl->Bodies.find(Entity);
	if (Found != Impl->Bodies.end() && Found->second.Character != nullptr)
	{
		Found->second.Character->AddImpulse(Impulse);
		return true;
	}
	if (Found == Impl->Bodies.end() || Found->second.Settings.Type != EBodyType::Dynamic)
	{
		return false;
	}
	Impl->GetBodyInterface().AddImpulse(Found->second.Id, ToJolt(Impulse));
	return true;
}

bool FPhysicsWorld::AddTorque(FEntity Entity, const glm::vec3& Torque)
{
	const auto Found = Impl->Bodies.find(Entity);
	if (Found == Impl->Bodies.end() || Found->second.Settings.Type != EBodyType::Dynamic)
	{
		return false;
	}
	Impl->GetBodyInterface().AddTorque(Found->second.Id, ToJolt(Torque));
	return true;
}

bool FPhysicsWorld::AddAngularImpulse(FEntity Entity, const glm::vec3& Impulse)
{
	const auto Found = Impl->Bodies.find(Entity);
	if (Found == Impl->Bodies.end() || Found->second.Settings.Type != EBodyType::Dynamic)
	{
		return false;
	}
	Impl->GetBodyInterface().AddAngularImpulse(Found->second.Id, ToJolt(Impulse));
	return true;
}

void FPhysicsWorld::SetGravity(const glm::vec3& NewGravity)
{
	if (NewGravity == GetGravity())
	{
		return;
	}
	Impl->System.SetGravity(ToJolt(NewGravity));
	for (const auto& [Entity, Record] : Impl->Bodies)
	{
		if (Record.Settings.Type == EBodyType::Dynamic)
		{
			Impl->GetBodyInterface().ActivateBody(Record.Id);
		}
	}
}

glm::vec3 FPhysicsWorld::GetGravity() const
{
	return ToGlm(Impl->System.GetGravity());
}

bool FPhysicsWorld::HasBody(FEntity Entity) const
{
	return Impl->Bodies.contains(Entity);
}

uint32 FPhysicsWorld::GetNumBodies() const
{
	return static_cast<uint32>(Impl->Bodies.size());
}
