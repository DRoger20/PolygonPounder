#pragma once

#include "Core/Log.h"
#include "Physics/PhysicsWorld.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

inline constexpr double FixedStep = 1.0 / 60.0;

/** A scene with a physics world and a large static floor whose top surface sits at y = 0. */
struct FPhysicsFixture
{
	FScene Scene;
	std::unique_ptr<FPhysicsWorld> World;
	FEntity Floor;

	explicit FPhysicsFixture(bool bWithFloor = true, uint32 NumWorkerThreads = 0, FMeshGeometrySource Meshes = {})
	{
		FPhysicsWorldDesc Desc;
		Desc.NumWorkerThreads = NumWorkerThreads;
		Desc.Meshes = std::move(Meshes);
		World = FPhysicsWorld::Create(Desc);
		REQUIRE(World != nullptr);
		if (bWithFloor)
		{
			Floor = MakeStaticBox("Floor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 0.5f, 20.0f));
		}
	}

	FEntity MakeStaticBox(const char* Name, const glm::vec3& Position, const glm::vec3& HalfExtents)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = Position;
		FRigidBodyComponent& Body = Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Entity);
		Body.Type = EBodyType::Static;
		FColliderComponent& Collider = Scene.GetRegistry().AddComponent<FColliderComponent>(Entity);
		Collider.HalfExtents = HalfExtents;
		return Entity;
	}

	/** A 1 m dynamic box with no damping, so motion matches the textbook formulas. */
	FEntity MakeBox(const glm::vec3& Position, const char* Name = "Box")
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = Position;
		FRigidBodyComponent& Body = Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Entity);
		Body.LinearDamping = 0.0f;
		Body.AngularDamping = 0.0f;
		Scene.GetRegistry().AddComponent<FColliderComponent>(Entity);
		return Entity;
	}

	FTransformComponent& Transform(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}
	FRigidBodyComponent& Body(FEntity Entity) { return Scene.GetRegistry().GetComponent<FRigidBodyComponent>(Entity); }
	FColliderComponent& Collider(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FColliderComponent>(Entity);
	}

	void Step(int32 NumSteps = 1)
	{
		for (int32 Index = 0; Index < NumSteps; ++Index)
		{
			World->Step(Scene, FixedStep);
		}
	}

	void StepSeconds(double Seconds) { Step(static_cast<int32>(std::lround(Seconds / FixedStep))); }
};

inline bool HasEvent(const std::vector<FCollisionEvent>& Events, ECollisionEventType Type, FEntity A, FEntity B)
{
	return std::any_of(Events.begin(),
					   Events.end(),
					   [&](const FCollisionEvent& Event)
					   {
						   return Event.Type == Type && ((Event.EntityA == A && Event.EntityB == B) ||
														 (Event.EntityA == B && Event.EntityB == A));
					   });
}

/** Collects warnings and errors while it lives. */
struct FWarningCapture
{
	std::vector<std::string> Messages;

	FWarningCapture()
	{
		FLog::SetSink(
			[this](ELogVerbosity Verbosity, const char*, const std::string& Message)
			{
				if (Verbosity <= ELogVerbosity::Warning)
				{
					Messages.push_back(Message);
				}
			});
	}

	~FWarningCapture() { FLog::SetSink(nullptr); }

	FWarningCapture(const FWarningCapture&) = delete;
	FWarningCapture& operator=(const FWarningCapture&) = delete;

	/** True if all that was logged is one message with this text in it; forgets it. */
	bool TakeOnly(const std::string& Text)
	{
		const bool bOnly = Messages.size() == 1 && Messages[0].find(Text) != std::string::npos;
		Messages.clear();
		return bOnly;
	}
};
