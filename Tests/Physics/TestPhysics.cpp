#include "Core/Animation.h"
#include "PhysicsFixture.h"

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

TEST_CASE("Physics world is created with the requested gravity")
{
	FPhysicsWorldDesc Desc;
	Desc.Gravity = glm::vec3(0.0f, -3.0f, 0.0f);
	const std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create(Desc);
	REQUIRE(World != nullptr);
	CHECK(World->GetGravity() == glm::vec3(0.0f, -3.0f, 0.0f));

	World->SetGravity(glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(World->GetGravity() == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(World->GetNumBodies() == 0);
}

TEST_CASE("Several physics worlds can coexist and be destroyed in any order")
{
	std::unique_ptr<FPhysicsWorld> First = FPhysicsWorld::Create();
	std::unique_ptr<FPhysicsWorld> Second = FPhysicsWorld::Create();
	REQUIRE(First != nullptr);
	REQUIRE(Second != nullptr);
	First.reset();

	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Box");
	Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Entity);
	Scene.GetRegistry().AddComponent<FColliderComponent>(Entity);
	Second->Step(Scene, FixedStep);
	CHECK(Second->HasBody(Entity));
	Second.reset();

	const std::unique_ptr<FPhysicsWorld> Third = FPhysicsWorld::Create();
	CHECK(Third != nullptr);
}

TEST_CASE("Free fall follows the gravity equation")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 20.0f, 0.0f));
	Fixture.StepSeconds(1.0);

	// Semi-implicit Euler overshoots the analytic 0.5 g t^2 by about 0.5 g dt t.
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(20.0f - 4.905f).epsilon(0.02));
	CHECK(Fixture.Body(Box).LinearVelocity.y == doctest::Approx(-9.81f).epsilon(0.01));
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(0.0f));
}

TEST_CASE("A dropped box comes to rest on a static floor")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 3.0f, 0.0f));
	Fixture.StepSeconds(3.0);

	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(glm::length(Fixture.Body(Box).LinearVelocity) < 0.05f);
	CHECK(glm::length(Fixture.Body(Box).AngularVelocity) < 0.05f);
	CHECK(glm::dot(Fixture.Transform(Box).Rotation, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) ==
		  doctest::Approx(1.0f).epsilon(0.001));
	CHECK(Fixture.World->GetNumBodies() == 2);
}

TEST_CASE("Static bodies never move")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Transform(Fixture.Floor).Position == glm::vec3(0.0f, -0.5f, 0.0f));
	CHECK_FALSE(Fixture.World->AddForce(Fixture.Floor, glm::vec3(0.0f, 100.0f, 0.0f)));
	CHECK_FALSE(Fixture.World->AddImpulse(Fixture.Floor, glm::vec3(0.0f, 100.0f, 0.0f)));
	(void)Box;
}

TEST_CASE("Gravity scale and the world gravity control acceleration")
{
	FPhysicsFixture Fixture(false);
	const FEntity Floating = Fixture.MakeBox(glm::vec3(0.0f, 10.0f, 0.0f), "Floating");
	Fixture.Body(Floating).GravityScale = 0.0f;
	const FEntity Heavy = Fixture.MakeBox(glm::vec3(5.0f, 10.0f, 0.0f), "Heavy");
	Fixture.Body(Heavy).GravityScale = 2.0f;

	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Floating).Position.y == doctest::Approx(10.0f).epsilon(0.001));
	CHECK(Fixture.Transform(Heavy).Position.y < 10.0f - 9.0f);

	Fixture.World->SetGravity(glm::vec3(0.0f));
	const float Before = Fixture.Transform(Heavy).Position.y;
	Fixture.Step(1);
	const float VelocityY = Fixture.Body(Heavy).LinearVelocity.y;
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Body(Heavy).LinearVelocity.y == doctest::Approx(VelocityY).epsilon(0.001));
	CHECK(Fixture.Transform(Heavy).Position.y < Before);
}

TEST_CASE("Impulses change velocity by impulse over mass")
{
	FPhysicsFixture Fixture(false);
	const FEntity Light = Fixture.MakeBox(glm::vec3(0.0f), "Light");
	const FEntity Heavy = Fixture.MakeBox(glm::vec3(0.0f, 0.0f, 10.0f), "Heavy");
	Fixture.Body(Light).GravityScale = 0.0f;
	Fixture.Body(Light).Mass = 2.0f;
	Fixture.Body(Heavy).GravityScale = 0.0f;
	Fixture.Body(Heavy).Mass = 8.0f;
	Fixture.Step(1);

	CHECK(Fixture.World->AddImpulse(Light, glm::vec3(4.0f, 0.0f, 0.0f)));
	CHECK(Fixture.World->AddImpulse(Heavy, glm::vec3(4.0f, 0.0f, 0.0f)));
	Fixture.Step(1);
	CHECK(Fixture.Body(Light).LinearVelocity.x == doctest::Approx(2.0f).epsilon(0.01));
	CHECK(Fixture.Body(Heavy).LinearVelocity.x == doctest::Approx(0.5f).epsilon(0.01));
}

TEST_CASE("Forces accelerate a body while they are applied")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f));
	Fixture.Body(Box).GravityScale = 0.0f;
	Fixture.Body(Box).Mass = 2.0f;
	Fixture.Step(1);

	for (int32 Index = 0; Index < 60; ++Index)
	{
		CHECK(Fixture.World->AddForce(Box, glm::vec3(10.0f, 0.0f, 0.0f)));
		Fixture.Step(1);
	}
	// a = F / m = 5 m/s^2 for one second.
	CHECK(Fixture.Body(Box).LinearVelocity.x == doctest::Approx(5.0f).epsilon(0.03));

	// Without further force the body keeps its velocity.
	Fixture.Step(30);
	CHECK(Fixture.Body(Box).LinearVelocity.x == doctest::Approx(5.0f).epsilon(0.03));
}

TEST_CASE("Torque and angular impulse spin a body")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f));
	Fixture.Body(Box).GravityScale = 0.0f;
	Fixture.Step(1);

	CHECK(Fixture.World->AddAngularImpulse(Box, glm::vec3(0.0f, 1.0f, 0.0f)));
	Fixture.Step(1);
	CHECK(Fixture.Body(Box).AngularVelocity.y > 0.1f);
	CHECK(std::abs(Fixture.Body(Box).AngularVelocity.x) < 1e-3f);

	const glm::quat Before = Fixture.Transform(Box).Rotation;
	Fixture.Step(30);
	CHECK(glm::abs(glm::dot(Before, Fixture.Transform(Box).Rotation)) < 0.9999f);

	const float SpinBefore = Fixture.Body(Box).AngularVelocity.z;
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Fixture.World->AddTorque(Box, glm::vec3(0.0f, 0.0f, 1.0f));
		Fixture.Step(1);
	}
	CHECK(Fixture.Body(Box).AngularVelocity.z > SpinBefore + 0.1f);
}

TEST_CASE("Forces and impulses on entities without a body are rejected")
{
	FPhysicsFixture Fixture(false);
	const FEntity Plain = Fixture.Scene.CreateEntity("Plain");
	Fixture.Step(1);
	CHECK_FALSE(Fixture.World->HasBody(Plain));
	CHECK_FALSE(Fixture.World->AddForce(Plain, glm::vec3(1.0f)));
	CHECK_FALSE(Fixture.World->AddImpulse(Plain, glm::vec3(1.0f)));
	CHECK_FALSE(Fixture.World->AddTorque(Plain, glm::vec3(1.0f)));
	CHECK_FALSE(Fixture.World->AddAngularImpulse(Plain, glm::vec3(1.0f)));
	CHECK_FALSE(Fixture.World->AddForce(NullEntity, glm::vec3(1.0f)));
}

TEST_CASE("Velocity components are synchronised both ways")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f));
	Fixture.Body(Box).GravityScale = 0.0f;
	Fixture.Body(Box).LinearVelocity = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(3.0f).epsilon(0.02));

	// Gameplay changes the velocity between steps and the simulation follows.
	Fixture.Body(Box).LinearVelocity = glm::vec3(0.0f, 0.0f, -2.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(3.0f).epsilon(0.02));
	CHECK(Fixture.Transform(Box).Position.z == doctest::Approx(-2.0f).epsilon(0.02));
	CHECK(Fixture.Body(Box).LinearVelocity.z == doctest::Approx(-2.0f).epsilon(0.01));
}

TEST_CASE("A sleeping body wakes up when its velocity is set")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.6f, 0.0f));
	Fixture.StepSeconds(2.0);
	REQUIRE(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.05));

	Fixture.Body(Box).LinearVelocity = glm::vec3(4.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(0.25);
	CHECK(Fixture.Transform(Box).Position.x > 0.3f);
}

TEST_CASE("Editing the transform teleports a dynamic body")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.6f, 0.0f));
	Fixture.StepSeconds(2.0);

	// The body is asleep on the floor; lifting it must wake it so that it falls again.
	Fixture.Transform(Box).Position = glm::vec3(5.0f, 4.0f, -3.0f);
	Fixture.Step(1);
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(5.0f).epsilon(0.001));
	CHECK(Fixture.Transform(Box).Position.z == doctest::Approx(-3.0f).epsilon(0.001));
	CHECK(Fixture.Transform(Box).Position.y > 3.9f);

	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(5.0f).epsilon(0.02));
}

TEST_CASE("Spheres and capsules rest at their own height")
{
	FPhysicsFixture Fixture;
	const FEntity Sphere = Fixture.MakeBox(glm::vec3(-3.0f, 2.0f, 0.0f), "Sphere");
	Fixture.Collider(Sphere).Shape = EColliderShape::Sphere;
	Fixture.Collider(Sphere).HalfExtents = glm::vec3(0.75f);

	const FEntity Capsule = Fixture.MakeBox(glm::vec3(3.0f, 3.0f, 0.0f), "Capsule");
	Fixture.Collider(Capsule).Shape = EColliderShape::Capsule;
	Fixture.Collider(Capsule).HalfExtents = glm::vec3(0.4f, 0.6f, 0.0f);
	Fixture.Body(Capsule).bLockRotation = true;

	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Sphere).Position.y == doctest::Approx(0.75f).epsilon(0.05));
	CHECK(Fixture.Transform(Capsule).Position.y == doctest::Approx(1.0f).epsilon(0.05));
}

TEST_CASE("Entity scale scales the collider")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 4.0f, 0.0f));
	Fixture.Transform(Box).Scale = glm::vec3(2.0f);
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(1.0f).epsilon(0.05));
}

TEST_CASE("Collider offset moves the collision shape away from the entity origin")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 3.0f, 0.0f));
	Fixture.Collider(Box).Offset = glm::vec3(0.0f, 1.0f, 0.0f);
	Fixture.StepSeconds(3.0);

	// The collider's bottom is half a metre above the origin + 1 m offset, so the origin sinks to -0.5.
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(-0.5f).epsilon(0.05));
}

TEST_CASE("Friction slows sliding bodies and a frictionless body keeps sliding")
{
	FPhysicsFixture Fixture;
	Fixture.Collider(Fixture.Floor).Friction = 1.0f;

	const FEntity Rough = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, -5.0f), "Rough");
	Fixture.Collider(Rough).Friction = 1.0f;
	Fixture.Body(Rough).LinearVelocity = glm::vec3(5.0f, 0.0f, 0.0f);

	const FEntity Ice = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 5.0f), "Ice");
	Fixture.Collider(Ice).Friction = 0.0f;
	Fixture.Body(Ice).LinearVelocity = glm::vec3(5.0f, 0.0f, 0.0f);

	Fixture.StepSeconds(1.5);
	CHECK(Fixture.Transform(Rough).Position.x < 2.5f);
	CHECK(Fixture.Transform(Ice).Position.x > 6.5f);
}

TEST_CASE("Restitution makes a body bounce")
{
	FPhysicsFixture Fixture;
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 4.0f, 0.0f), "Ball");
	Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
	Fixture.Collider(Ball).HalfExtents = glm::vec3(0.5f);
	Fixture.Collider(Ball).Restitution = 0.9f;

	const FEntity Dead = Fixture.MakeBox(glm::vec3(5.0f, 4.0f, 0.0f), "Dead");
	Fixture.Collider(Dead).Shape = EColliderShape::Sphere;
	Fixture.Collider(Dead).HalfExtents = glm::vec3(0.5f);

	bool bLanded = false;
	float BounceApex = 0.0f;
	float DeadApex = 0.0f;
	for (int32 Index = 0; Index < 240; ++Index)
	{
		Fixture.Step(1);
		const float Height = Fixture.Transform(Ball).Position.y;
		if (Height < 0.55f)
		{
			bLanded = true;
		}
		else if (bLanded)
		{
			BounceApex = std::max(BounceApex, Height);
		}
		if (Fixture.Transform(Dead).Position.y < 0.55f)
		{
			DeadApex = std::max(DeadApex, Fixture.Transform(Dead).Position.y);
		}
	}
	CHECK(bLanded);
	CHECK(BounceApex > 2.0f);
	CHECK(DeadApex < 0.6f);
}

TEST_CASE("A kinematic platform carries the bodies on top of it")
{
	FPhysicsFixture Fixture;
	const FEntity Platform = Fixture.Scene.CreateEntity("Platform");
	Fixture.Transform(Platform).Position = glm::vec3(0.0f, 1.0f, 0.0f);
	FRigidBodyComponent& PlatformBody = Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Platform);
	PlatformBody.Type = EBodyType::Kinematic;
	FColliderComponent& PlatformCollider = Fixture.Scene.GetRegistry().AddComponent<FColliderComponent>(Platform);
	PlatformCollider.HalfExtents = glm::vec3(3.0f, 0.25f, 3.0f);
	PlatformCollider.Friction = 1.0f;

	const FEntity Cargo = Fixture.MakeBox(glm::vec3(0.0f, 1.8f, 0.0f), "Cargo");
	Fixture.Collider(Cargo).Friction = 1.0f;
	Fixture.StepSeconds(1.0);
	REQUIRE(Fixture.Transform(Cargo).Position.y == doctest::Approx(1.75f).epsilon(0.05));

	// Move the platform 2 m/s along +X by editing its transform each step.
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Fixture.Transform(Platform).Position.x += 2.0f / 60.0f;
		Fixture.Step(1);
	}
	CHECK(Fixture.Transform(Platform).Position.x == doctest::Approx(2.0f).epsilon(0.001));
	CHECK(std::abs(Fixture.Transform(Cargo).Position.x - 2.0f) < 0.35f);
	CHECK(Fixture.Transform(Cargo).Position.y == doctest::Approx(1.75f).epsilon(0.05));

	// Once nobody edits the transform any more the platform stands still instead of drifting on.
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Platform).Position.x == doctest::Approx(2.0f).epsilon(0.001));
	CHECK(std::abs(Fixture.Transform(Cargo).Position.x - 2.0f) < 0.6f);
	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(-0.5f, 5.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 10.0f, Hit, Cargo));
	CHECK(Hit.Entity == Platform);
	CHECK(Hit.Position.y == doctest::Approx(1.25f).epsilon(0.01));
}

TEST_CASE("Velocity components are ignored for kinematic bodies")
{
	FPhysicsFixture Fixture(false);
	const FEntity Platform = Fixture.Scene.CreateEntity("Platform");
	Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Platform).Type = EBodyType::Kinematic;
	Fixture.Scene.GetRegistry().AddComponent<FColliderComponent>(Platform);
	Fixture.Body(Platform).LinearVelocity = glm::vec3(5.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(1.0);

	FRaycastHit Hit;
	CHECK(Fixture.World->Raycast(glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 10.0f, Hit));
	CHECK(Fixture.Transform(Platform).Position == glm::vec3(0.0f));
}

TEST_CASE("Triggers report enter and exit without blocking")
{
	FPhysicsFixture Fixture(false);
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(2.0f, 0.5f, 2.0f));
	Fixture.Collider(Zone).bIsTrigger = true;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 6.0f, 0.0f));

	bool bEntered = false;
	bool bExited = false;
	bool bEnterWasTrigger = false;
	float LowestY = 100.0f;
	for (int32 Index = 0; Index < 120; ++Index)
	{
		Fixture.Step(1);
		LowestY = std::min(LowestY, Fixture.Transform(Box).Position.y);
		for (const FCollisionEvent& Event : Fixture.World->GetCollisionEvents())
		{
			if (HasEvent({Event}, ECollisionEventType::Begin, Zone, Box))
			{
				bEntered = true;
				bEnterWasTrigger = Event.bTrigger;
			}
			if (HasEvent({Event}, ECollisionEventType::End, Zone, Box))
			{
				CHECK(bEntered);
				bExited = true;
			}
		}
	}
	CHECK(bEntered);
	CHECK(bEnterWasTrigger);
	CHECK(bExited);
	// The trigger never stopped the box.
	CHECK(LowestY < -2.0f);
}

TEST_CASE("Collision begin and end events name both entities")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 1.5f, 0.0f));

	bool bBegan = false;
	bool bBeganAsTrigger = true;
	for (int32 Index = 0; Index < 90 && !bBegan; ++Index)
	{
		Fixture.Step(1);
		for (const FCollisionEvent& Event : Fixture.World->GetCollisionEvents())
		{
			if (HasEvent({Event}, ECollisionEventType::Begin, Fixture.Floor, Box))
			{
				bBegan = true;
				bBeganAsTrigger = Event.bTrigger;
			}
		}
	}
	CHECK(bBegan);
	CHECK_FALSE(bBeganAsTrigger);

	// The event list is replaced on every step.
	Fixture.StepSeconds(0.1);
	CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Fixture.Floor, Box));

	// Lifting the box away ends the contact.
	Fixture.Transform(Box).Position = glm::vec3(0.0f, 8.0f, 0.0f);
	bool bEnded = false;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Fixture.Step(1);
		bEnded = bEnded || HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Fixture.Floor, Box);
	}
	CHECK(bEnded);
}

TEST_CASE("Destroying an entity removes its body and reports the contact ending")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.55f, 0.0f));
	Fixture.StepSeconds(0.5);
	REQUIRE(Fixture.World->HasBody(Box));
	REQUIRE(Fixture.World->GetNumBodies() == 2);

	Fixture.Scene.DestroyEntity(Box);
	bool bEnded = false;
	Fixture.Step(1);
	bEnded = HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Fixture.Floor, Box);
	if (!bEnded)
	{
		Fixture.Step(1);
		bEnded = HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Fixture.Floor, Box);
	}
	CHECK(bEnded);
	CHECK_FALSE(Fixture.World->HasBody(Box));
	CHECK(Fixture.World->GetNumBodies() == 1);
}

TEST_CASE("Removing a RigidBody leaves the body standing, and adding it back lets it fall on")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 4.0f, 0.0f));
	Fixture.Step(1);
	REQUIRE(Fixture.World->HasBody(Box));

	Fixture.Scene.GetRegistry().RemoveComponent<FRigidBodyComponent>(Box);
	Fixture.Step(1);
	CHECK(Fixture.World->HasBody(Box));
	const float Frozen = Fixture.Transform(Box).Position.y;
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(Frozen));

	Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Box);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.World->HasBody(Box));
	CHECK(Fixture.Transform(Box).Position.y < Frozen - 0.5f);

	Fixture.Scene.GetRegistry().RemoveComponent<FColliderComponent>(Box);
	Fixture.Step(1);
	CHECK_FALSE(Fixture.World->HasBody(Box));
}

TEST_CASE("A collider without a RigidBody is solid and stays where it is")
{
	FPhysicsFixture Fixture(false);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	const auto MakeCollider = [&](const char* Name, const glm::vec3& Position, const glm::vec3& Scale)
	{
		const FEntity Entity = Fixture.Scene.CreateEntity(Name);
		Fixture.Transform(Entity).Position = Position;
		Fixture.Transform(Entity).Scale = Scale;
		Registry.AddComponent<FColliderComponent>(Entity);
		return Entity;
	};
	const FEntity Ground = MakeCollider("Ground", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(20.0f, 1.0f, 20.0f));
	const FEntity Trigger = MakeCollider("Trigger", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(1.0f));
	Fixture.Collider(Trigger).bIsTrigger = true;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 4.0f, 0.0f));
	// A collider on a part of the box is a part of its body, and not one of its own, which would be in the box's way.
	const FEntity Part = MakeCollider("Part", glm::vec3(0.0f, -0.2f, 0.0f), glm::vec3(1.0f));
	const FEntity Holder = Fixture.Scene.CreateEntity("Holder");
	REQUIRE(Fixture.Scene.SetParent(Holder, Box));
	REQUIRE(Fixture.Scene.SetParent(Part, Holder));
	bool bEntered = false;
	for (int32 Step = 0; Step < 120; ++Step)
	{
		Fixture.Step();
		bEntered = bEntered || HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Trigger, Box);
	}
	CHECK(bEntered);
	CHECK(Fixture.World->GetNumBodies() == 3);
	CHECK_FALSE(Fixture.World->HasBody(Part));
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.7f).epsilon(0.02));
	CHECK(Fixture.Transform(Ground).Position.y == -0.5f);
	CHECK_FALSE(Fixture.World->AddImpulse(Ground, glm::vec3(0.0f, 10.0f, 0.0f)));

	// Moved, it takes its place there, and what it held up falls.
	Fixture.Transform(Ground).Position.y = -2.5f;
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(-1.3f).epsilon(0.02));
	// On its own again, the part is solid.
	REQUIRE(Fixture.Scene.SetParent(Part, NullEntity));
	Fixture.Step();
	CHECK(Fixture.World->HasBody(Part));
}

TEST_CASE("Raycasts hit the nearest solid body and report position, normal and entity")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f));
	Fixture.Step(1);

	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -2.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Box);
	CHECK(Hit.Distance == doctest::Approx(9.0f).epsilon(0.01));
	CHECK(Hit.Position.y == doctest::Approx(1.0f).epsilon(0.01));
	CHECK(Hit.Normal.y == doctest::Approx(1.0f).epsilon(0.01));

	REQUIRE(Fixture.World->Raycast(glm::vec3(5.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Fixture.Floor);
	CHECK(Hit.Distance == doctest::Approx(10.0f).epsilon(0.01));

	// Sideways into the box side.
	REQUIRE(Fixture.World->Raycast(glm::vec3(-5.0f, 0.5f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Box);
	CHECK(Hit.Normal.x == doctest::Approx(-1.0f).epsilon(0.01));
	CHECK(Hit.Distance == doctest::Approx(4.5f).epsilon(0.01));
}

TEST_CASE("Raycasts respect range, ignored entities, triggers and degenerate input")
{
	FPhysicsFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f));
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(1.0f));
	Fixture.Collider(Zone).bIsTrigger = true;
	Fixture.Step(1);

	FRaycastHit Hit;
	CHECK_FALSE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 3.0f, Hit));
	CHECK_FALSE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f), 20.0f, Hit));
	CHECK_FALSE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 0.0f, Hit));

	// The trigger at y = 5 is skipped, so the ray reaches the box below it.
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Box);

	// Ignoring the box lets the ray continue to the floor.
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit, Box));
	CHECK(Hit.Entity == Fixture.Floor);
}

TEST_CASE("Sphere overlaps find nearby colliders, triggers included, without duplicates")
{
	FPhysicsFixture Fixture;
	const FEntity Near = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 0.0f), "Near");
	const FEntity Far = Fixture.MakeBox(glm::vec3(10.0f, 0.5f, 0.0f), "Far");
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(1.5f, 0.5f, 0.0f), glm::vec3(0.5f));
	Fixture.Collider(Zone).bIsTrigger = true;
	Fixture.Step(1);

	const std::vector<FEntity> Hits = Fixture.World->OverlapSphere(glm::vec3(0.5f, 0.5f, 0.0f), 1.5f);
	CHECK(std::count(Hits.begin(), Hits.end(), Near) == 1);
	CHECK(std::count(Hits.begin(), Hits.end(), Zone) == 1);
	CHECK(std::count(Hits.begin(), Hits.end(), Far) == 0);

	CHECK(Fixture.World->OverlapSphere(glm::vec3(0.0f, 50.0f, 0.0f), 1.0f).empty());
	CHECK(Fixture.World->OverlapSphere(glm::vec3(0.0f), 0.0f).empty());
}

TEST_CASE("Child entities simulate in world space and write back in local space")
{
	FPhysicsFixture Fixture;
	const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
	Fixture.Transform(Parent).Position = glm::vec3(10.0f, 0.0f, 0.0f);
	Fixture.Transform(Parent).Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));

	const FEntity Child = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Child");
	REQUIRE(Fixture.Scene.SetParent(Child, Parent));
	Fixture.Step(1);
	CHECK(glm::vec3(Fixture.Scene.GetWorldMatrix(Child)[3]).x == doctest::Approx(10.0f).epsilon(0.001));

	Fixture.StepSeconds(3.0);
	const glm::mat4 World = Fixture.Scene.GetWorldMatrix(Child);
	CHECK(World[3].x == doctest::Approx(10.0f).epsilon(0.01));
	CHECK(World[3].y == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(std::abs(World[3].z) < 0.02f);
	// The parent is untouched and the child's local scale is preserved.
	CHECK(Fixture.Transform(Parent).Position == glm::vec3(10.0f, 0.0f, 0.0f));
	CHECK(Fixture.Transform(Child).Scale == glm::vec3(1.0f));
	// The local height is the world height since the parent's rotation is about Y.
	CHECK(Fixture.Transform(Child).Position.y == doctest::Approx(0.5f).epsilon(0.05));
}

TEST_CASE("Locking rotation keeps a body upright")
{
	FPhysicsFixture Fixture;
	const FEntity Locked = Fixture.MakeBox(glm::vec3(-3.0f, 2.0f, 0.0f), "Locked");
	Fixture.Body(Locked).bLockRotation = true;
	Fixture.Body(Locked).AngularVelocity = glm::vec3(2.0f, 3.0f, 4.0f);
	const FEntity Free = Fixture.MakeBox(glm::vec3(3.0f, 2.0f, 0.0f), "Free");
	Fixture.Body(Free).AngularVelocity = glm::vec3(2.0f, 3.0f, 4.0f);

	Fixture.StepSeconds(1.0);
	CHECK(glm::abs(glm::dot(Fixture.Transform(Locked).Rotation, glm::quat(1.0f, 0.0f, 0.0f, 0.0f))) ==
		  doctest::Approx(1.0f).epsilon(0.0001));
	CHECK(glm::abs(glm::dot(Fixture.Transform(Free).Rotation, glm::quat(1.0f, 0.0f, 0.0f, 0.0f))) < 0.99f);
}

TEST_CASE("Changing a body's type at runtime rebuilds it")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 10.0f, 0.0f));
	Fixture.StepSeconds(0.5);
	const float Fallen = Fixture.Transform(Box).Position.y;
	REQUIRE(Fallen < 9.5f);

	Fixture.Body(Box).Type = EBodyType::Static;
	Fixture.Step(1);
	const float Frozen = Fixture.Transform(Box).Position.y;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(Frozen));

	Fixture.Body(Box).Type = EBodyType::Dynamic;
	Fixture.Body(Box).LinearVelocity = glm::vec3(0.0f);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Transform(Box).Position.y < Frozen - 0.5f);
}

TEST_CASE("Changing collider size at runtime changes what rays hit")
{
	FPhysicsFixture Fixture;
	const FEntity Wall = Fixture.MakeStaticBox("Wall", glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f));
	Fixture.Step(1);

	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(-10.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Distance == doctest::Approx(9.0f).epsilon(0.01));

	Fixture.Collider(Wall).HalfExtents = glm::vec3(3.0f, 1.0f, 1.0f);
	Fixture.Step(1);
	REQUIRE(Fixture.World->Raycast(glm::vec3(-10.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Distance == doctest::Approx(7.0f).epsilon(0.01));

	// Moving a static body edits its world position directly.
	Fixture.Transform(Wall).Position.x = 4.0f;
	Fixture.Step(1);
	REQUIRE(Fixture.World->Raycast(glm::vec3(-10.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Distance == doctest::Approx(11.0f).epsilon(0.01));
}

TEST_CASE("Degenerate collider sizes are clamped instead of crashing")
{
	FPhysicsFixture Fixture;
	const FEntity Zero = Fixture.MakeBox(glm::vec3(0.0f, 2.0f, 0.0f), "Zero");
	Fixture.Collider(Zero).HalfExtents = glm::vec3(0.0f);
	const FEntity Negative = Fixture.MakeBox(glm::vec3(4.0f, 2.0f, 0.0f), "Negative");
	Fixture.Collider(Negative).HalfExtents = glm::vec3(-0.5f);
	const FEntity NoScale = Fixture.MakeBox(glm::vec3(-4.0f, 2.0f, 0.0f), "NoScale");
	Fixture.Transform(NoScale).Scale = glm::vec3(0.0f);
	const FEntity NoMass = Fixture.MakeBox(glm::vec3(8.0f, 2.0f, 0.0f), "NoMass");
	Fixture.Body(NoMass).Mass = 0.0f;

	Fixture.StepSeconds(2.0);
	for (const FEntity Entity : {Zero, Negative, NoScale, NoMass})
	{
		CHECK(Fixture.World->HasBody(Entity));
		CHECK(std::isfinite(Fixture.Transform(Entity).Position.y));
		CHECK(Fixture.Transform(Entity).Position.y < 2.0f);
	}
	CHECK(Fixture.Transform(Negative).Position.y == doctest::Approx(0.5f).epsilon(0.05));
}

TEST_CASE("Zero or negative time steps do nothing")
{
	FPhysicsFixture Fixture(false);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f));
	Fixture.World->Step(Fixture.Scene, 0.0);
	Fixture.World->Step(Fixture.Scene, -1.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(5.0f));
}

TEST_CASE("A large time step is split into several collision steps")
{
	FPhysicsFixture Fixture;
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 1.0f, 0.0f), "Ball");
	Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
	Fixture.Collider(Ball).HalfExtents = glm::vec3(0.1f);
	Fixture.Body(Ball).LinearVelocity = glm::vec3(0.0f, -30.0f, 0.0f);
	Fixture.Body(Ball).GravityScale = 0.0f;

	// 30 m/s over 1/15 s is 2 m of travel per step, far more than the ball's size.
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Fixture.World->Step(Fixture.Scene, 1.0 / 15.0);
	}
	CHECK(Fixture.Transform(Ball).Position.y > 0.0f);
}

TEST_CASE("Simulation on worker threads matches the free-fall equation too")
{
	FPhysicsFixture Fixture(true, 2);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 3.0f, 0.0f));
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.05));
}

TEST_CASE("Many bodies stack and settle")
{
	FPhysicsFixture Fixture;
	std::vector<FEntity> Boxes;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Boxes.push_back(Fixture.MakeBox(glm::vec3(0.0f, 0.55f + static_cast<float>(Index) * 1.05f, 0.0f)));
	}
	Fixture.StepSeconds(4.0);
	for (int32 Index = 0; Index < 5; ++Index)
	{
		CHECK(Fixture.Transform(Boxes[static_cast<size_t>(Index)]).Position.y ==
			  doctest::Approx(0.5f + static_cast<float>(Index)).epsilon(0.06));
		CHECK(std::abs(Fixture.Transform(Boxes[static_cast<size_t>(Index)]).Position.x) < 0.1f);
	}
}

TEST_CASE("The physics system steps the world from the fixed update")
{
	FScene Scene;
	const FEntity Box = Scene.CreateEntity("Box");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Position = glm::vec3(0.0f, 10.0f, 0.0f);
	Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Box);
	Scene.GetRegistry().AddComponent<FColliderComponent>(Box);

	FPhysicsSystem System(FPhysicsWorld::Create());
	for (int32 Index = 0; Index < 30; ++Index)
	{
		System.OnFixedUpdate(Scene, FixedStep);
	}
	CHECK(System.GetWorld().HasBody(Box));
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Position.y < 10.0f - 0.5f);
}

TEST_CASE("Every step is counted, and the collision events belong to the latest step")
{
	FPhysicsFixture Fixture;
	CHECK(Fixture.World->GetStepCount() == 0);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 0.49f, 0.0f));
	Fixture.Step(1);
	CHECK(Fixture.World->GetStepCount() == 1);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Fixture.Floor, Box));
	Fixture.Step(1);
	CHECK(Fixture.World->GetStepCount() == 2);
	CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Fixture.Floor, Box));
	// Steps that simulate nothing still count: they replace the event list too.
	Fixture.World->Step(Fixture.Scene, 0.0);
	CHECK(Fixture.World->GetStepCount() == 3);
	CHECK(Fixture.World->GetCollisionEvents().empty());

	// The world is usable through the interface scripts and other modules see.
	const IPhysicsWorld& Interface = *Fixture.World;
	CHECK(Interface.GetStepCount() == 3);
	CHECK(Interface.GetGravity() == glm::vec3(0.0f, -9.81f, 0.0f));
}

TEST_CASE("Bodies on a bone are where it is in the world, and fall from there")
{
	FPhysicsFixture Fixture;
	FScene& Scene = Fixture.Scene;
	std::vector<FSkeletonBone> Bones(1);
	Bones[0].Name = "Hand";
	Bones[0].Rest.Position = glm::vec3(0.0f, 2.0f, 0.0f);
	FAnimationLibrary Library;
	const FEntity Model = Scene.CreateEntity("Model");
	Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Model).SkeletonId =
		Library.AddSkeleton(FSkeleton(std::move(Bones)));
	const auto AddToHand = [&](const char* Name, float X, EBodyType Type)
	{
		const FEntity Entity = Fixture.MakeBox(glm::vec3(X, 0.0f, 0.0f), Name);
		Fixture.Body(Entity).Type = Type;
		REQUIRE(Scene.SetParent(Entity, Model));
		Scene.GetRegistry().AddComponent<FBoneAttachmentComponent>(Entity).Bone = "Hand";
		return Entity;
	};
	const FEntity Shield = AddToHand("Shield", 0.0f, EBodyType::Kinematic);
	const FEntity Dropped = AddToHand("Dropped", 3.0f, EBodyType::Dynamic);
	Library.UpdatePoses(Scene);
	Fixture.Step();
	FRaycastHit Hit;
	REQUIRE(Fixture.World->Raycast(glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Shield);
	CHECK(Hit.Position.y == doctest::Approx(2.5f));
	REQUIRE(Fixture.World->Raycast(glm::vec3(3.0f, 10.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit));
	CHECK(Hit.Entity == Dropped);
	CHECK(Hit.Position.y == doctest::Approx(2.5f).epsilon(0.01));

	// It lies on the floor, half a metre high, which is 1.5 m below the hand.
	Fixture.StepSeconds(3.0);
	CHECK(Scene.GetWorldMatrix(Dropped)[3].y == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(Fixture.Transform(Dropped).Position.y == doctest::Approx(-1.5f).epsilon(0.05));
	CHECK(Scene.GetWorldMatrix(Shield)[3].y == doctest::Approx(2.0f));
}
