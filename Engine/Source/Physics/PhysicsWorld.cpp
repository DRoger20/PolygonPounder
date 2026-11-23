#include "Physics/PhysicsWorld.h"

#include "Core/Assert.h"
#include "Core/Log.h"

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
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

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

// ---- Collision layers: static geometry only collides with things that move ----

namespace Layers
{
constexpr JPH::ObjectLayer NonMoving = 0;
constexpr JPH::ObjectLayer Moving = 1;
constexpr JPH::ObjectLayer Count = 2;
} // namespace Layers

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
		return A == Layers::Moving || B == Layers::Moving;
	}
};

class FBroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
{
public:
	JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }

	JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer Layer) const override
	{
		return Layer == Layers::NonMoving ? BroadPhaseLayers::NonMoving : BroadPhaseLayers::Moving;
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
		return Layer == Layers::Moving || BroadPhaseLayer == BroadPhaseLayers::Moving;
	}
};

// ---- Conversions ----

JPH::Vec3 ToJolt(const glm::vec3& V)
{
	return JPH::Vec3(V.x, V.y, V.z);
}

JPH::Quat ToJolt(const glm::quat& Q)
{
	return JPH::Quat(Q.x, Q.y, Q.z, Q.w);
}

glm::vec3 ToGlm(JPH::Vec3Arg V)
{
	return glm::vec3(V.GetX(), V.GetY(), V.GetZ());
}

glm::quat ToGlm(JPH::QuatArg Q)
{
	return glm::quat(Q.GetW(), Q.GetX(), Q.GetY(), Q.GetZ());
}

void DecomposeWorld(const glm::mat4& M, glm::vec3& OutPosition, glm::quat& OutRotation, glm::vec3& OutScale)
{
	OutPosition = glm::vec3(M[3]);
	OutScale = glm::vec3(glm::length(glm::vec3(M[0])), glm::length(glm::vec3(M[1])), glm::length(glm::vec3(M[2])));
	const glm::vec3 SafeScale = glm::max(OutScale, glm::vec3(1e-6f));
	const glm::mat3 Rotation{
		glm::vec3(M[0]) / SafeScale.x, glm::vec3(M[1]) / SafeScale.y, glm::vec3(M[2]) / SafeScale.z};
	OutRotation = glm::normalize(glm::quat_cast(Rotation));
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

/** Contact callbacks arrive on worker threads in the middle of a step, so they only record raw body ids. */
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

	void
	OnContactAdded(const JPH::Body& A, const JPH::Body& B, const JPH::ContactManifold&, JPH::ContactSettings&) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Events.push_back({ECollisionEventType::Begin,
						  A.GetID().GetIndexAndSequenceNumber(),
						  B.GetID().GetIndexAndSequenceNumber(),
						  A.IsSensor() || B.IsSensor()});
	}

	void OnContactRemoved(const JPH::SubShapeIDPair& Pair) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Events.push_back({ECollisionEventType::End,
						  Pair.GetBody1ID().GetIndexAndSequenceNumber(),
						  Pair.GetBody2ID().GetIndexAndSequenceNumber(),
						  false});
	}

	std::vector<FRawEvent> TakeEvents()
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		std::vector<FRawEvent> Result;
		Result.swap(Events);
		return Result;
	}

private:
	std::mutex Mutex;
	std::vector<FRawEvent> Events;
};

/** Skips triggers and (optionally) one body. */
class FRaycastFilter final : public JPH::BodyFilter
{
public:
	explicit FRaycastFilter(JPH::BodyID InIgnored) : Ignored(InIgnored) {}

	bool ShouldCollideLocked(const JPH::Body& Body) const override
	{
		return !Body.IsSensor() && Body.GetID() != Ignored;
	}

private:
	JPH::BodyID Ignored;
};

/** What the world last applied to a body, used to detect edits made to the components since. */
struct FBodyRecord
{
	JPH::BodyID Id;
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
	return A.Shape == B.Shape && A.HalfExtents == B.HalfExtents && A.Offset == B.Offset && A.bIsTrigger == B.bIsTrigger;
}
} // namespace

struct FPhysicsWorld::FImpl
{
	FPhysicsWorldDesc Desc;
	FBroadPhaseLayerInterface BroadPhaseLayerInterface;
	FObjectVsBroadPhaseLayerFilter ObjectVsBroadPhaseFilter;
	FObjectLayerPairFilter ObjectLayerPairFilter;
	JPH::PhysicsSystem System;
	std::unique_ptr<JPH::TempAllocatorImpl> TempAllocator;
	std::unique_ptr<JPH::JobSystem> Jobs;
	FContactListener Listener;

	std::unordered_map<FEntity, FBodyRecord> Bodies;
	std::unordered_map<uint32, FEntity> BodyToEntity;
	/** Bodies destroyed this step: Jolt still reports their contact removals during the next update. */
	std::unordered_map<uint32, FEntity> Retired;

	JPH::BodyInterface& GetBodyInterface() { return System.GetBodyInterface(); }

	JPH::ShapeRefC CreateShape(const FColliderComponent& Collider, const glm::vec3& Scale) const;
	bool CreateBody(FEntity Entity,
					const FRigidBodyComponent& Body,
					const FColliderComponent& Collider,
					const glm::vec3& Position,
					const glm::quat& Rotation,
					const glm::vec3& Scale);
	void DestroyBody(FEntity Entity);
	void SyncBody(FEntity Entity,
				  FBodyRecord& Record,
				  const FRigidBodyComponent& Body,
				  const FColliderComponent& Collider,
				  const glm::vec3& Position,
				  const glm::quat& Rotation,
				  const glm::vec3& Scale,
				  float DeltaSeconds);
	FEntity ResolveBody(uint32 BodyKey) const;
};

JPH::ShapeRefC FPhysicsWorld::FImpl::CreateShape(const FColliderComponent& Collider, const glm::vec3& Scale) const
{
	constexpr float MinSize = 0.005f;
	const glm::vec3 AbsScale = glm::abs(Scale);
	JPH::ShapeRefC Shape;

	switch (Collider.Shape)
	{
		case EColliderShape::Box:
		{
			const glm::vec3 Half = glm::max(glm::abs(Collider.HalfExtents) * AbsScale, glm::vec3(MinSize));
			const float MinHalf = std::min({Half.x, Half.y, Half.z});
			const float Convex = std::min(JPH::cDefaultConvexRadius, MinHalf * 0.5f);
			Shape = JPH::BoxShapeSettings(ToJolt(Half), Convex).Create().Get();
			break;
		}
		case EColliderShape::Sphere:
		{
			const float Radius =
				std::max(std::abs(Collider.HalfExtents.x) * std::max({AbsScale.x, AbsScale.y, AbsScale.z}), MinSize);
			Shape = JPH::SphereShapeSettings(Radius).Create().Get();
			break;
		}
		case EColliderShape::Capsule:
		{
			const float Radius = std::max(std::abs(Collider.HalfExtents.x) * std::max(AbsScale.x, AbsScale.z), MinSize);
			const float HalfHeight = std::max(std::abs(Collider.HalfExtents.y) * AbsScale.y, MinSize);
			Shape = JPH::CapsuleShapeSettings(HalfHeight, Radius).Create().Get();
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

bool FPhysicsWorld::FImpl::CreateBody(FEntity Entity,
									  const FRigidBodyComponent& Body,
									  const FColliderComponent& Collider,
									  const glm::vec3& Position,
									  const glm::quat& Rotation,
									  const glm::vec3& Scale)
{
	const JPH::ShapeRefC Shape = CreateShape(Collider, Scale);
	if (Shape == nullptr)
	{
		PP_LOG(Physics, Error, "Failed to create a collision shape for entity %u", Entity.Index);
		return false;
	}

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

	JPH::BodyCreationSettings Settings(Shape,
									   ToJolt(Position),
									   ToJolt(Rotation),
									   MotionType,
									   Body.Type == EBodyType::Static ? Layers::NonMoving : Layers::Moving);
	Settings.mFriction = Collider.Friction;
	Settings.mRestitution = Collider.Restitution;
	Settings.mIsSensor = Collider.bIsTrigger;
	Settings.mLinearDamping = Body.LinearDamping;
	Settings.mAngularDamping = Body.AngularDamping;
	Settings.mGravityFactor = Body.GravityScale;
	if (Body.Type == EBodyType::Dynamic)
	{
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

	const JPH::BodyID Id = GetBodyInterface().CreateAndAddBody(
		Settings, Body.Type == EBodyType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
	if (Id.IsInvalid())
	{
		PP_LOG(Physics, Error, "Out of physics bodies (limit %u)", Desc.MaxBodies);
		return false;
	}

	FBodyRecord Record;
	Record.Id = Id;
	Record.Settings = Body;
	Record.Collider = Collider;
	Record.Scale = Scale;
	Record.LastPosition = Position;
	Record.LastRotation = Rotation;
	Record.LastLinearVelocity = Body.LinearVelocity;
	Record.LastAngularVelocity = Body.AngularVelocity;
	Bodies[Entity] = Record;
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
	JPH::BodyInterface& Interface = GetBodyInterface();
	Interface.RemoveBody(Id);
	Interface.DestroyBody(Id);
	Retired[Id.GetIndexAndSequenceNumber()] = Entity;
	BodyToEntity.erase(Id.GetIndexAndSequenceNumber());
	Bodies.erase(Found);
}

void FPhysicsWorld::FImpl::SyncBody(FEntity Entity,
									FBodyRecord& Record,
									const FRigidBodyComponent& Body,
									const FColliderComponent& Collider,
									const glm::vec3& Position,
									const glm::quat& Rotation,
									const glm::vec3& Scale,
									float DeltaSeconds)
{
	const bool bRebuild = !SameShape(Record.Collider, Collider) || Record.Settings.Type != Body.Type ||
						  Record.Settings.Mass != Body.Mass || Record.Settings.bLockRotation != Body.bLockRotation ||
						  !NearlyEqual(Record.Scale, Scale, 1e-4f);
	if (bRebuild)
	{
		DestroyBody(Entity);
		CreateBody(Entity, Body, Collider, Position, Rotation, Scale);
		return;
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
	if (Body.Type == EBodyType::Dynamic)
	{
		if (Record.Settings.GravityScale != Body.GravityScale)
		{
			Interface.SetGravityFactor(Id, Body.GravityScale);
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
	if (!NearlyEqual(Position, Record.LastPosition, 1e-4f) || !NearlyEqual(Rotation, Record.LastRotation))
	{
		if (Body.Type == EBodyType::Kinematic)
		{
			Interface.MoveKinematic(Id, ToJolt(Position), ToJolt(Rotation), DeltaSeconds);
			Record.bKinematicMoving = true;
		}
		else
		{
			Interface.SetPositionAndRotation(Id,
											 ToJolt(Position),
											 ToJolt(Rotation),
											 Body.Type == EBodyType::Static ? JPH::EActivation::DontActivate
																			: JPH::EActivation::Activate);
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
	Impl.System.SetContactListener(&Impl.Listener);
	return World;
}

void FPhysicsWorld::Step(FScene& Scene, double DeltaSeconds)
{
	FImpl& I = *Impl;
	CollisionEvents.clear();
	if (DeltaSeconds <= 0.0)
	{
		return;
	}
	const float Dt = static_cast<float>(DeltaSeconds);
	FRegistry& Registry = Scene.GetRegistry();

	// ---- Bodies for every entity that has both components ----
	std::vector<FEntity> Active;
	Registry.ForEach<FRigidBodyComponent, FColliderComponent>(
		[&](FEntity Entity, FRigidBodyComponent&, FColliderComponent&) { Active.push_back(Entity); });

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
	}

	uint32 NumCreated = 0;
	for (const FEntity Entity : Active)
	{
		const FRigidBodyComponent& Body = Registry.GetComponent<FRigidBodyComponent>(Entity);
		const FColliderComponent& Collider = Registry.GetComponent<FColliderComponent>(Entity);

		glm::vec3 Position;
		glm::quat Rotation;
		glm::vec3 Scale;
		DecomposeWorld(Scene.GetWorldMatrix(Entity), Position, Rotation, Scale);

		const auto Found = I.Bodies.find(Entity);
		if (Found == I.Bodies.end())
		{
			NumCreated += I.CreateBody(Entity, Body, Collider, Position, Rotation, Scale) ? 1u : 0u;
		}
		else
		{
			I.SyncBody(Entity, Found->second, Body, Collider, Position, Rotation, Scale, Dt);
		}
	}
	if (NumCreated >= 64)
	{
		// A burst of new bodies (a scene load) is worth a better broad phase tree.
		I.System.OptimizeBroadPhase();
	}

	// ---- Simulate ----
	const int CollisionSteps = std::clamp(static_cast<int>(std::ceil(Dt * 55.0f)), 1, 8);
	const JPH::EPhysicsUpdateError Error = I.System.Update(Dt, CollisionSteps, I.TempAllocator.get(), I.Jobs.get());
	if (Error != JPH::EPhysicsUpdateError::None)
	{
		PP_LOG(Physics,
			   Warning,
			   "Physics update reported an error (0x%x): some bodies or contacts were dropped",
			   static_cast<unsigned>(Error));
	}

	// ---- Write dynamic bodies back into the scene ----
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
		const FEntity Parent = Scene.GetParent(Entity);
		if (Parent.IsNull())
		{
			Transform.Position = WorldPosition;
			Transform.Rotation = WorldRotation;
		}
		else
		{
			// Keep the entity's own world scale while converting the simulated pose into the parent's space.
			glm::vec3 ParentPosition;
			glm::quat ParentRotation;
			glm::vec3 ParentScale;
			DecomposeWorld(Scene.GetWorldMatrix(Parent), ParentPosition, ParentRotation, ParentScale);
			const glm::mat4 WorldMatrix = glm::translate(glm::mat4(1.0f), WorldPosition) *
										  glm::mat4_cast(WorldRotation) * glm::scale(glm::mat4(1.0f), Record.Scale);
			const glm::mat4 LocalMatrix = glm::inverse(Scene.GetWorldMatrix(Parent)) * WorldMatrix;
			glm::vec3 LocalScale;
			DecomposeWorld(LocalMatrix, Transform.Position, Transform.Rotation, LocalScale);
		}

		// Remember what the scene now says so the next step only reacts to genuine outside edits.
		glm::vec3 ReadScale;
		DecomposeWorld(Scene.GetWorldMatrix(Entity), Record.LastPosition, Record.LastRotation, ReadScale);
	}

	// ---- Collision events ----
	for (const FContactListener::FRawEvent& Raw : I.Listener.TakeEvents())
	{
		const FEntity A = I.ResolveBody(Raw.BodyA);
		const FEntity B = I.ResolveBody(Raw.BodyB);
		if (A.IsNull() || B.IsNull())
		{
			continue;
		}
		bool bTrigger = Raw.bSensor;
		for (const FEntity Entity : {A, B})
		{
			if (const auto Found = I.Bodies.find(Entity); Found != I.Bodies.end() && Found->second.Collider.bIsTrigger)
			{
				bTrigger = true;
			}
		}
		CollisionEvents.push_back(FCollisionEvent{Raw.Type, A, B, bTrigger});
	}
	I.Retired.clear();
}

bool FPhysicsWorld::Raycast(const glm::vec3& Origin,
							const glm::vec3& Direction,
							float MaxDistance,
							FRaycastHit& OutHit,
							FEntity IgnoreEntity) const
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
	JPH::RayCastResult Hit;
	const FRaycastFilter Filter(Ignored);
	if (!Impl->System.GetNarrowPhaseQuery().CastRay(Ray, Hit, {}, {}, Filter))
	{
		return false;
	}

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

std::vector<FEntity> FPhysicsWorld::OverlapSphere(const glm::vec3& Center, float Radius) const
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
													Collector);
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
	Impl->System.SetGravity(ToJolt(NewGravity));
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
