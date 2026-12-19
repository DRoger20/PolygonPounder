#include "Physics/PhysicsWorld.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Physics/Character.h"
#include "Physics/Joints.h"
#include "Physics/JoltConversions.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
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
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
// ---- Jolt global setup (shared by every world in the process) ----

std::mutex GJoltMutex;
int32 GJoltRefCount = 0;

void JoltTrace(const char* Format, ...)
{
	char Buffer[1024];
	va_list Args;
	va_start(Args, Format);
	std::vsnprintf(Buffer, sizeof(Buffer), Format, Args);
	va_end(Args);
	PP_LOG(Physics, Log, "Jolt: %s", Buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailed(const char* Expression, const char* Message, const char* File, JPH::uint Line)
{
	ReportAssertFailure(Expression, File, static_cast<int32>(Line), Message);
}
#endif

void AcquireJolt()
{
	std::lock_guard<std::mutex> Lock(GJoltMutex);
	if (GJoltRefCount++ == 0)
	{
		JPH::RegisterDefaultAllocator();
		JPH::Trace = JoltTrace;
#ifdef JPH_ENABLE_ASSERTS
		JPH::AssertFailed = JoltAssertFailed;
#endif
		JPH::Factory::sInstance = new JPH::Factory();
		JPH::RegisterTypes();
	}
}

void ReleaseJolt()
{
	std::lock_guard<std::mutex> Lock(GJoltMutex);
	if (--GJoltRefCount == 0)
	{
		JPH::UnregisterTypes();
		delete JPH::Factory::sInstance;
		JPH::Factory::sInstance = nullptr;
	}
}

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

/**
 * Takes an entity's matrix apart. A matrix does not say which axes were mirrored, so the signs of the scale are those
 * of EntityScale, the entity's own: the rotation is then the one it was given, not one that stands in for a mirroring.
 * Where a mirrored parent leaves a mirroring unaccounted for, it goes to X.
 */
void DecomposeMatrix(const glm::mat4& M,
					 const glm::vec3& EntityScale,
					 glm::vec3& OutPosition,
					 glm::quat& OutRotation,
					 glm::vec3& OutScale)
{
	OutPosition = glm::vec3(M[3]);
	glm::mat3 Axes(M);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const float Length = glm::length(Axes[Axis]);
		OutScale[Axis] = EntityScale[Axis] < 0.0f ? -Length : Length;
	}
	if ((glm::determinant(Axes) < 0.0f) != (OutScale.x * OutScale.y * OutScale.z < 0.0f))
	{
		OutScale.x = -OutScale.x;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const float Length = std::max(std::abs(OutScale[Axis]), 1e-6f);
		Axes[Axis] /= OutScale[Axis] < 0.0f ? -Length : Length;
	}
	OutRotation = glm::normalize(glm::quat_cast(Axes));
}

bool NearlyEqual(const glm::vec3& A, const glm::vec3& B, float Tolerance)
{
	return glm::all(glm::lessThanEqual(glm::abs(A - B), Tolerance * (glm::vec3(1.0f) + glm::abs(B))));
}

bool NearlyEqual(const glm::quat& A, const glm::quat& B)
{
	const glm::quat Other = glm::dot(A, B) < 0.0f ? -B : B;
	return glm::length(glm::vec4(A.x - Other.x, A.y - Other.y, A.z - Other.z, A.w - Other.w)) < 1e-5f;
}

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
	};

	/** The joints that keep bodies from colliding. They have to outlive every step. */
	const FJointSet* Joints = nullptr;

	JPH::ValidateResult
	OnContactValidate(const JPH::Body& A, const JPH::Body& B, JPH::RVec3Arg, const JPH::CollideShapeResult&) override
	{
		return Joints->ShouldIgnoreContacts(A.GetID(), B.GetID())
				   ? JPH::ValidateResult::RejectAllContactsForThisBodyPair
				   : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
	}

	void OnContactAdded(const JPH::Body& A,
						const JPH::Body& B,
						const JPH::ContactManifold& Manifold,
						JPH::ContactSettings&) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back(
			{{JPH::BodyID(), JPH::SubShapeIDPair(A.GetID(), Manifold.mSubShapeID1, B.GetID(), Manifold.mSubShapeID2)},
			 true,
			 A.IsSensor() || B.IsSensor()});
	}

	void OnContactRemoved(const JPH::SubShapeIDPair& Parts) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back({{JPH::BodyID(), Parts}, false, false});
	}

	/** For what Jolt's characters run into, which is not part of the simulation. Triggers are. */
	void OnCharacterTouch(JPH::BodyID Character, JPH::BodyID Other, JPH::SubShapeID Part, bool bTouches)
	{
		// The lower id comes first, as in the simulation.
		const JPH::SubShapeIDPair Parts = Character < Other
											  ? JPH::SubShapeIDPair(Character, JPH::SubShapeID(), Other, Part)
											  : JPH::SubShapeIDPair(Other, Part, Character, JPH::SubShapeID());
		std::lock_guard<std::mutex> Lock(Mutex);
		Changes.push_back({{Character, Parts}, bTouches, false});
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
					Changes.push_back({Contact, false, false});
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
		};
		std::vector<FChangedPair> ChangedPairs;
		std::set<FBodyPair> Seen;
		for (const FBodyPair& Bodies : Woken)
		{
			Seen.insert(Bodies);
			ChangedPairs.push_back({Bodies, true});
		}
		Woken.clear();
		for (const FContactChange& Change : Changes)
		{
			const FBodyPair Bodies(Change.Contact.Parts.GetBody1ID().GetIndexAndSequenceNumber(),
								   Change.Contact.Parts.GetBody2ID().GetIndexAndSequenceNumber());
			if (Seen.insert(Bodies).second)
			{
				ChangedPairs.push_back({Bodies, Touches.contains(Bodies)});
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
				Events.push_back({ECollisionEventType::Begin, Pair.Bodies.first, Pair.Bodies.second, bSensor});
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
				Events.push_back({ECollisionEventType::End, Pair.Bodies.first, Pair.Bodies.second, bSensor});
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
	};

	/** The contacts between two bodies; none while they rest. */
	struct FTouch
	{
		std::set<FContact> Contacts;
		bool bSensor = false;
	};

	std::mutex Mutex;
	std::vector<FContactChange> Changes;
	/** Every pair of bodies that touches now. */
	std::map<FBodyPair, FTouch> Touches;
	/** The ones among them that are at rest, so that Jolt reports no contacts for them. */
	std::set<FBodyPair> Resting;
	/** The ones that were, until this step. */
	std::vector<FBodyPair> Woken;
};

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

/** For raycasts: the solid bodies in some layers, but for (optionally) one. */
class FRaycastFilter final : public JPH::BodyFilter
{
public:
	FRaycastFilter(JPH::BodyID InIgnored, uint32 InLayers) : Ignored(InIgnored), Layers(InLayers) {}

	bool ShouldCollideLocked(const JPH::Body& Body) const override
	{
		return !Body.IsSensor() && Body.GetID() != Ignored && IsInLayers(Body, Layers);
	}

private:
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
	FCharacterFilter(const JPH::PhysicsSystem& System, const FJointSet& InJoints, JPH::BodyID InCharacter)
		: Joints(InJoints), Character(InCharacter)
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
			   Group.CanCollide(Body.GetCollisionGroup()) && !Joints.ShouldIgnoreContacts(Character, Body.GetID());
	}

private:
	const FJointSet& Joints;
	JPH::BodyID Character;
	JPH::CollisionGroup Group;
	bool bTrigger = true;
};

/** What the scene says about one body. */
struct FBodyState
{
	/** Whether an FCharacterComponent moves it. To the rest of the world a character is a kinematic body. */
	bool bCharacter = false;
	FRigidBodyComponent Body;
	/** Its MeshId is the mesh the shape is made from, wherever it was named, and invalid for shapes without one. */
	FColliderComponent Collider;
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
	FColliderComponent Collider;
	glm::vec3 Scale{1.0f};
	/** World transform both the scene and the body agreed on at the end of the last step. */
	glm::vec3 LastPosition{0.0f};
	glm::quat LastRotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 LastLinearVelocity{0.0f};
	glm::vec3 LastAngularVelocity{0.0f};
	/** A kinematic body was given a velocity by MoveKinematic and must be stopped once the edits end. */
	bool bKinematicMoving = false;
};

bool SameShape(const FColliderComponent& A, const FColliderComponent& B)
{
	return A.Shape == B.Shape && A.HalfExtents == B.HalfExtents && A.MeshId == B.MeshId && A.Offset == B.Offset &&
		   A.bIsTrigger == B.bIsTrigger;
}

/** An entity above this one has a physics body that moves it along, or could. */
bool HasBodyAbove(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	for (FEntity Above = Scene.GetParent(Entity); !Above.IsNull(); Above = Scene.GetParent(Above))
	{
		if (Registry.HasComponent<FRigidBodyComponent>(Above) || Registry.HasComponent<FCharacterComponent>(Above))
		{
			return true;
		}
	}
	return false;
}

FBodyState ReadBodyState(const FScene& Scene, FEntity Entity)
{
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
		State.Body.Type = EBodyType::Static;
	}
	State.Collider = Registry.GetComponent<FColliderComponent>(Entity);
	if (State.Collider.Shape != EColliderShape::ConvexHull && State.Collider.Shape != EColliderShape::Mesh)
	{
		State.Collider.MeshId = InvalidMeshId;
	}
	else if (State.Collider.MeshId == InvalidMeshId)
	{
		const FMeshRendererComponent* MeshRenderer = Registry.FindComponent<FMeshRendererComponent>(Entity);
		State.Collider.MeshId = MeshRenderer != nullptr ? MeshRenderer->MeshId : InvalidMeshId;
	}
	DecomposeMatrix(Scene.GetWorldMatrix(Entity),
					Registry.GetComponent<FTransformComponent>(Entity).Scale,
					State.Position,
					State.Rotation,
					State.Scale);
	return State;
}

/** Why a mesh is no good for collision, or nullptr if it is. Model files may hold anything. */
const char* FindGeometryProblem(const FMeshGeometry& Geometry)
{
	if (Geometry.Indices.empty() || Geometry.Indices.size() % 3 != 0 ||
		std::any_of(Geometry.Indices.begin(),
					Geometry.Indices.end(),
					[&](uint32 Index) { return Index >= Geometry.Positions.size(); }))
	{
		return "its mesh has no valid triangles";
	}
	if (std::any_of(Geometry.Positions.begin(),
					Geometry.Positions.end(),
					[](const glm::vec3& Position)
					{ return glm::any(glm::isnan(Position)) || glm::any(glm::isinf(Position)); }))
	{
		return "its mesh has corners at positions that are not finite";
	}
	return nullptr;
}

/** The least half size of a shape along any axis, in metres: thinner bodies do not collide reliably. */
constexpr float MinHalfSize = 0.005f;

JPH::ShapeSettings::ShapeResult MakeConvexHull(const FMeshGeometry& Geometry)
{
	JPH::Array<JPH::Vec3> Points;
	Points.reserve(Geometry.Positions.size());
	glm::vec3 Min(Geometry.Positions.front());
	glm::vec3 Max(Min);
	for (const glm::vec3& Position : Geometry.Positions)
	{
		Points.push_back(ToJolt(Position));
		Min = glm::min(Min, Position);
		Max = glm::max(Max, Position);
	}
	const glm::vec3 Size = Max - Min;
	const float LargestSize = std::max({Size.x, Size.y, Size.z});
	const auto Wrap = [LargestSize](const JPH::Array<JPH::Vec3>& Corners)
	{
		JPH::ConvexHullShapeSettings Settings(Corners);
		// How far corners may stick out of the hull: a millimetre, less for small things such as dice.
		Settings.mHullTolerance = std::min(Settings.mHullTolerance, 1e-3f * LargestSize);
		return Settings.Create();
	};
	const JPH::ShapeSettings::ShapeResult Result = Wrap(Points);
	if (Result.HasError())
	{
		return Result;
	}

	// The hull of a flat mesh, such as a plane, has no inside, which a solid body needs. It gets a little thickness.
	const JPH::ConvexHullShape* Hull = static_cast<const JPH::ConvexHullShape*>(Result.Get().GetPtr());
	if (Hull->GetInnerRadius() > 1e-4f * LargestSize)
	{
		return Result;
	}
	// The big faces of something thin are the ones nearest its middle.
	const JPH::Array<JPH::Plane>& Planes = Hull->GetPlanes();
	const JPH::Plane& Face =
		*std::max_element(Planes.begin(),
						  Planes.end(),
						  [](const JPH::Plane& A, const JPH::Plane& B) { return A.GetConstant() < B.GetConstant(); });
	const JPH::Vec3 Thickness = Face.GetNormal() * std::min(MinHalfSize, 0.01f * LargestSize);
	JPH::Array<JPH::Vec3> BothSides;
	BothSides.reserve(Points.size() * 2);
	for (const JPH::Vec3& Point : Points)
	{
		BothSides.push_back(Point - Thickness);
		BothSides.push_back(Point + Thickness);
	}
	return Wrap(BothSides);
}

JPH::ShapeSettings::ShapeResult MakeTriangleMesh(const FMeshGeometry& Geometry)
{
	// Given loose triangles, Jolt joins their corners. The mesh repeats corners where normals or texture coordinates
	// differ, and bodies that slide over it would catch on edges whose triangles do not know of each other.
	JPH::TriangleList Triangles;
	Triangles.reserve(Geometry.Indices.size() / 3);
	for (size_t Index = 0; Index < Geometry.Indices.size(); Index += 3)
	{
		Triangles.push_back(JPH::Triangle(ToJolt(Geometry.Positions[Geometry.Indices[Index]]),
										  ToJolt(Geometry.Positions[Geometry.Indices[Index + 1]]),
										  ToJolt(Geometry.Positions[Geometry.Indices[Index + 2]])));
	}
	return JPH::MeshShapeSettings(Triangles).Create();
}
} // namespace

struct FPhysicsWorld::FImpl
{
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
	/**
	 * Shapes made from meshes, at their own scale, shared by every body that uses them: by kind, mesh id and the axes
	 * they are mirrored on (a bit for each).
	 */
	std::map<std::tuple<EColliderShape, uint32, uint32>, JPH::ShapeRefC> MeshShapes;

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

	/** The shape of a mesh, mirrored where Scale is negative but not scaled, or nullptr with the reason in OutError. */
	JPH::ShapeRefC GetMeshShape(EColliderShape Kind, uint32 MeshId, const glm::vec3& Scale, std::string& OutError);
	JPH::ShapeRefC CreateShape(const FColliderComponent& Collider, const glm::vec3& Scale, std::string& OutError);
	/**
	 * The shape of an entity's body, or nullptr, which is logged and noted in Shapeless. Name is the entity's, for
	 * messages.
	 */
	JPH::ShapeRefC CreateBodyShape(FEntity Entity, const std::string& Name, const FBodyState& State);
	JPH::BodyID CreateRigidBody(const JPH::Shape& Shape, const FBodyState& State);
	std::unique_ptr<FCharacter> CreateCharacter(const JPH::Shape& Shape, const FBodyState& State);
	bool CreateBody(FEntity Entity, const std::string& Name, const FBodyState& State);
	void DestroyBody(FEntity Entity);
	void
	SyncBody(FEntity Entity, const std::string& Name, FBodyRecord& Record, const FBodyState& State, float DeltaSeconds);
	/** To be called before the simulation step, and WriteBackCharacter after it. */
	void MoveCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds);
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

JPH::ShapeRefC
FPhysicsWorld::FImpl::GetMeshShape(EColliderShape Kind, uint32 MeshId, const glm::vec3& Scale, std::string& OutError)
{
	if (MeshId == InvalidMeshId)
	{
		OutError = "its collider needs a mesh, and neither the Collider nor a MeshRenderer names one";
		return nullptr;
	}
	const glm::bvec3 Mirrored = glm::lessThan(Scale, glm::vec3(0.0f));
	const uint32 MirroredAxes = (Mirrored.x ? 1u : 0u) | (Mirrored.y ? 2u : 0u) | (Mirrored.z ? 4u : 0u);
	const std::tuple<EColliderShape, uint32, uint32> Key(Kind, MeshId, MirroredAxes);
	if (const auto Found = MeshShapes.find(Key); Found != MeshShapes.end())
	{
		return Found->second;
	}
	const FMeshGeometry* Geometry = Desc.Meshes ? Desc.Meshes(MeshId) : nullptr;
	if (Geometry == nullptr)
	{
		OutError = "its collider's mesh is not available";
		return nullptr;
	}
	if (const char* Problem = FindGeometryProblem(*Geometry))
	{
		OutError = Problem;
		return nullptr;
	}
	// Jolt could mirror the shape with a negative scale, but then reports a negative inner radius for it, which is
	// wrong for bodies that are swept.
	FMeshGeometry MirroredGeometry;
	if (MirroredAxes != 0)
	{
		MirroredGeometry = *Geometry;
		for (glm::vec3& Position : MirroredGeometry.Positions)
		{
			Position *= glm::mix(glm::vec3(1.0f), glm::vec3(-1.0f), Mirrored);
		}
		if (Mirrored.x != (Mirrored.y != Mirrored.z))
		{
			// An odd number of mirrored axes turns triangles inside out.
			for (size_t Index = 0; Index < MirroredGeometry.Indices.size(); Index += 3)
			{
				std::swap(MirroredGeometry.Indices[Index + 1], MirroredGeometry.Indices[Index + 2]);
			}
		}
		Geometry = &MirroredGeometry;
	}
	const JPH::ShapeSettings::ShapeResult Result =
		Kind == EColliderShape::ConvexHull ? MakeConvexHull(*Geometry) : MakeTriangleMesh(*Geometry);
	if (Result.HasError())
	{
		OutError = Result.GetError().c_str();
		return nullptr;
	}
	return MeshShapes.emplace(Key, Result.Get()).first->second;
}

JPH::ShapeRefC
FPhysicsWorld::FImpl::CreateShape(const FColliderComponent& Collider, const glm::vec3& Scale, std::string& OutError)
{
	const glm::vec3 AbsScale = glm::abs(Scale);
	JPH::ShapeRefC Shape;

	switch (Collider.Shape)
	{
		case EColliderShape::Box:
		{
			const glm::vec3 Half = glm::max(glm::abs(Collider.HalfExtents) * AbsScale, glm::vec3(MinHalfSize));
			const float MinHalf = std::min({Half.x, Half.y, Half.z});
			const float Convex = std::min(JPH::cDefaultConvexRadius, MinHalf * 0.5f);
			Shape = JPH::BoxShapeSettings(ToJolt(Half), Convex).Create().Get();
			break;
		}
		case EColliderShape::Sphere:
		{
			const float Radius = std::max(
				std::abs(Collider.HalfExtents.x) * std::max({AbsScale.x, AbsScale.y, AbsScale.z}), MinHalfSize);
			Shape = JPH::SphereShapeSettings(Radius).Create().Get();
			break;
		}
		case EColliderShape::Capsule:
		{
			const float Radius =
				std::max(std::abs(Collider.HalfExtents.x) * std::max(AbsScale.x, AbsScale.z), MinHalfSize);
			const float HalfHeight = std::max(std::abs(Collider.HalfExtents.y) * AbsScale.y, MinHalfSize);
			Shape = JPH::CapsuleShapeSettings(HalfHeight, Radius).Create().Get();
			break;
		}
		case EColliderShape::ConvexHull:
		case EColliderShape::Mesh:
		{
			Shape = GetMeshShape(Collider.Shape, Collider.MeshId, Scale, OutError);
			if (Shape != nullptr && AbsScale != glm::vec3(1.0f))
			{
				// The scale goes around the shape, so copies of all sizes share it. It cannot be 0.
				Shape = JPH::ScaledShapeSettings(Shape, ToJolt(glm::max(AbsScale, glm::vec3(1e-3f)))).Create().Get();
			}
			break;
		}
	}

	if (Shape != nullptr && Collider.Offset != glm::vec3(0.0f))
	{
		Shape = JPH::RotatedTranslatedShapeSettings(ToJolt(Collider.Offset * Scale), JPH::Quat::sIdentity(), Shape)
					.Create()
					.Get();
	}
	return Shape;
}

JPH::ShapeRefC FPhysicsWorld::FImpl::CreateBodyShape(FEntity Entity, const std::string& Name, const FBodyState& State)
{
	FColliderComponent Shaped = State.Collider;
	if (Shaped.Shape == EColliderShape::Mesh && (State.bCharacter || State.Body.Type == EBodyType::Dynamic))
	{
		PP_LOG(Physics,
			   Warning,
			   "'%s' is %s, and Mesh colliders are for static and kinematic bodies: it gets the mesh's convex hull",
			   Name.c_str(),
			   State.bCharacter ? "a character" : "dynamic");
		Shaped.Shape = EColliderShape::ConvexHull;
	}
	std::string Error;
	JPH::ShapeRefC Shape = CreateShape(Shaped, State.Scale, Error);
	if (Shape == nullptr)
	{
		PP_LOG(Physics, Warning, "'%s' has no physics body: %s", Name.c_str(), Error.c_str());
		Shapeless[Entity] = State;
	}
	else
	{
		Shapeless.erase(Entity);
	}
	return Shape;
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

std::unique_ptr<FCharacter> FPhysicsWorld::FImpl::CreateCharacter(const JPH::Shape& Shape, const FBodyState& State)
{
	std::unique_ptr<FCharacter> Character =
		std::make_unique<FCharacter>(System,
									 Shape,
									 State.Position,
									 State.Rotation,
									 ObjectLayers::Moving,
									 [this](JPH::BodyID Self, JPH::BodyID Other, JPH::SubShapeID Part, bool bTouches)
									 { Listener.OnCharacterTouch(Self, Other, Part, bTouches); });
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

bool FPhysicsWorld::FImpl::CreateBody(FEntity Entity, const std::string& Name, const FBodyState& State)
{
	const JPH::ShapeRefC Shape = CreateBodyShape(Entity, Name, State);
	if (Shape == nullptr)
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
		Record.Id = CreateRigidBody(*Shape, State);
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
	Retired[Id.GetIndexAndSequenceNumber()] = Entity;
	BodyToEntity.erase(Id.GetIndexAndSequenceNumber());
	Bodies.erase(Found);
}

void FPhysicsWorld::FImpl::SyncBody(
	FEntity Entity, const std::string& Name, FBodyRecord& Record, const FBodyState& State, float DeltaSeconds)
{
	const auto& [bCharacter, Body, Collider, Position, Rotation, Scale] = State;
	const bool bReshape = !SameShape(Record.Collider, Collider) || !NearlyEqual(Record.Scale, Scale, 1e-4f);
	// A character changes its shape while it goes on, to crouch.
	const bool bRebuild = bCharacter != (Record.Character != nullptr) || (bReshape && !bCharacter) ||
						  Record.Collider.bIsTrigger != Collider.bIsTrigger || Record.Settings.Type != Body.Type ||
						  Record.Settings.Mass != Body.Mass || Record.Settings.bLockRotation != Body.bLockRotation;
	if (bRebuild)
	{
		DestroyBody(Entity);
		CreateBody(Entity, Name, State);
		return;
	}
	if (bReshape)
	{
		const JPH::ShapeRefC Shape = CreateBodyShape(Entity, Name, State);
		if (Shape == nullptr)
		{
			DestroyBody(Entity);
			return;
		}
		Record.Character->SetShape(*Shape, *TempAllocator);
		Record.Scale = Scale;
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
		else if (Body.Type == EBodyType::Kinematic)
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
						   FCharacterFilter(System, Joints, Record.Id),
						   *TempAllocator);
	const JPH::BodyID Ground = Record.Character->GetGroundBody();
	Component.Ground = Ground.IsInvalid() ? NullEntity : ResolveBody(Ground.GetIndexAndSequenceNumber());
}

void FPhysicsWorld::FImpl::WriteBackCharacter(FScene& Scene, FEntity Entity, FBodyRecord& Record, float DeltaSeconds)
{
	Record.Character->Settle(DeltaSeconds, FCharacterFilter(System, Joints, Record.Id), *TempAllocator);

	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = Record.Character->GetPosition();
	if (!Scene.GetParent(Entity).IsNull())
	{
		Transform.Position =
			glm::vec3(glm::inverse(Scene.GetParentMatrix(Entity)) * glm::vec4(Transform.Position, 1.0f));
	}
	Record.LastPosition = glm::vec3(Scene.GetWorldMatrix(Entity)[3]);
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

FPhysicsWorld::~FPhysicsWorld()
{
	if (Impl)
	{
		// Bodies must go before the system that owns them, and Jolt's globals must outlive them.
		Impl.reset();
		ReleaseJolt();
	}
}

std::unique_ptr<FPhysicsWorld> FPhysicsWorld::Create(const FPhysicsWorldDesc& Desc)
{
	AcquireJolt();
	std::unique_ptr<FPhysicsWorld> World(new FPhysicsWorld());
	World->Impl = std::make_unique<FImpl>();
	FImpl& Impl = *World->Impl;
	Impl.Desc = Desc;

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

void FPhysicsWorld::Step(FScene& Scene, double DeltaSeconds)
{
	FImpl& I = *Impl;
	CollisionEvents.clear();
	++StepCount;
	if (DeltaSeconds <= 0.0)
	{
		return;
	}
	const float Dt = static_cast<float>(DeltaSeconds);
	FRegistry& Registry = Scene.GetRegistry();

	// ---- Bodies for every entity that has the components ----
	std::vector<FEntity> Characters;
	Registry.ForEach<FCharacterComponent, FColliderComponent>(
		[&](FEntity Entity, FCharacterComponent&, FColliderComponent&) { Characters.push_back(Entity); });
	std::vector<FEntity> Active = Characters;
	Registry.ForEach<FColliderComponent>(
		[&](FEntity Entity, FColliderComponent&)
		{
			if (!Registry.HasComponent<FCharacterComponent>(Entity) &&
				(Registry.HasComponent<FRigidBodyComponent>(Entity) || !HasBodyAbove(Scene, Entity)))
			{
				Active.push_back(Entity);
			}
		});

	{
		const std::unordered_set<FEntity> ActiveSet(Active.begin(), Active.end());
		std::vector<FEntity> Stale;
		for (const auto& [Entity, Record] : I.Bodies)
		{
			if (!ActiveSet.contains(Entity))
			{
				Stale.push_back(Entity);
			}
		}
		for (const FEntity Entity : Stale)
		{
			I.DestroyBody(Entity);
		}
		std::erase_if(I.Shapeless, [&](const auto& Entry) { return !ActiveSet.contains(Entry.first); });
	}

	uint32 NumCreated = 0;
	for (const FEntity Entity : Active)
	{
		const FBodyState State = ReadBodyState(Scene, Entity);
		const std::string& Name = Registry.GetComponent<FNameComponent>(Entity).Name;
		if (const auto Found = I.Bodies.find(Entity); Found != I.Bodies.end())
		{
			I.SyncBody(Entity, Name, Found->second, State, Dt);
			continue;
		}
		const auto Failed = I.Shapeless.find(Entity);
		if (Failed != I.Shapeless.end() && SameShape(Failed->second.Collider, State.Collider) &&
			Failed->second.Body.Type == State.Body.Type && Failed->second.bCharacter == State.bCharacter)
		{
			continue;
		}
		if (State.bCharacter && Registry.HasComponent<FRigidBodyComponent>(Entity))
		{
			PP_LOG(Physics, Warning, "'%s' has a Character, so its RigidBody does nothing", Name.c_str());
		}
		NumCreated += I.CreateBody(Entity, Name, State) ? 1u : 0u;
	}
	if (NumCreated >= 64)
	{
		// A burst of new bodies (a scene load) is worth a better broad phase tree.
		I.System.OptimizeBroadPhase();
	}
	for (const JPH::BodyID Id : I.Arrived)
	{
		I.WakeAround(Id);
	}
	I.Arrived.clear();
	I.Joints.Sync(Scene,
				  [&I](FEntity Entity) -> std::optional<FJointBody>
				  {
					  const auto Found = I.Bodies.find(Entity);
					  if (Found == I.Bodies.end())
					  {
						  return std::nullopt;
					  }
					  const FBodyRecord& Record = Found->second;
					  return FJointBody{Record.Id, Record.LastPosition, Record.LastRotation, Record.Scale};
				  });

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
		CollisionEvents.push_back(FCollisionEvent{Raw.Type, A, B, Raw.bSensor});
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
	const FRaycastFilter Filter(Ignored, Layers);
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
	OutHit.Position = ToGlm(JPH::Vec3(Position));
	OutHit.Distance = Hit.mFraction * MaxDistance;
	OutHit.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
	JPH::BodyLockRead Lock(Impl->System.GetBodyLockInterface(), Hit.mBodyID);
	if (Lock.Succeeded())
	{
		OutHit.Normal = ToGlm(Lock.GetBody().GetWorldSpaceSurfaceNormal(Hit.mSubShapeID2, Position));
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
