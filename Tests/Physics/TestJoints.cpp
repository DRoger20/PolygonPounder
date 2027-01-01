#include "PhysicsFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Joints between bodies, and between bodies and the world.

namespace
{
struct FJointFixture : FPhysicsFixture
{
	explicit FJointFixture(bool bWithFloor = false) : FPhysicsFixture(bWithFloor) {}

	FJointComponent& AddJoint(FEntity Entity, EJointType Type, FEntity Connected = NullEntity)
	{
		FJointComponent& Joint = Scene.GetRegistry().AddComponent<FJointComponent>(Entity);
		Joint.Type = Type;
		Joint.Connected = Connected;
		return Joint;
	}
	FJointComponent& Joint(FEntity Entity) { return Scene.GetRegistry().GetComponent<FJointComponent>(Entity); }

	/** A point of an entity in the world. */
	glm::vec3 PointOf(FEntity Entity, const glm::vec3& Local) const
	{
		return glm::vec3(Scene.GetWorldMatrix(Entity) * glm::vec4(Local, 1.0f));
	}

	/** An arm one metre to the right of its hinge at (0, 5, 0), around Z, that gravity pulls down: to negative angles.
	 */
	FEntity MakeArm()
	{
		const FEntity Arm = MakeBox(glm::vec3(1.0f, 5.0f, 0.0f), "Arm");
		Collider(Arm).HalfExtents = glm::vec3(1.0f, 0.1f, 0.1f);
		FJointComponent& Hinge = AddJoint(Arm, EJointType::Hinge);
		Hinge.Anchor = glm::vec3(-1.0f, 0.0f, 0.0f);
		Hinge.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
		return Arm;
	}
};

bool IsNear(const glm::vec3& A, const glm::vec3& B, float Tolerance = 0.02f)
{
	return glm::distance(A, B) <= Tolerance;
}
} // namespace

TEST_CASE("A ball joint holds a point of a body and lets it turn")
{
	FJointFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(2.0f, 5.0f, 0.0f));
	Fixture.AddJoint(Box, EJointType::Ball).Anchor = glm::vec3(-2.0f, 0.0f, 0.0f);
	float Lowest = 5.0f;
	for (int32 Index = 0; Index < 180; ++Index)
	{
		Fixture.Step();
		REQUIRE(IsNear(Fixture.PointOf(Box, glm::vec3(-2.0f, 0.0f, 0.0f)), glm::vec3(0.0f, 5.0f, 0.0f)));
		Lowest = std::min(Lowest, Fixture.Transform(Box).Position.y);
	}
	CHECK(Lowest == doctest::Approx(3.0f).epsilon(0.02));
	CHECK(Fixture.Joint(Box).Position == 0.0f);
}

TEST_CASE("A fixed joint makes one thing of two bodies")
{
	FJointFixture Fixture(true);
	const FEntity Base = Fixture.MakeBox(glm::vec3(0.0f, 3.0f, 0.0f), "Base");
	Fixture.Transform(Base).Rotation = glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const FEntity Part = Fixture.MakeBox(glm::vec3(1.5f, 3.5f, 0.2f), "Part");
	Fixture.Transform(Part).Rotation = glm::angleAxis(glm::radians(50.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.AddJoint(Part, EJointType::Fixed, Base);
	const auto GetRelative = [&]
	{ return glm::inverse(Fixture.Scene.GetWorldMatrix(Base)) * Fixture.Scene.GetWorldMatrix(Part); };
	const glm::mat4 Before = GetRelative();
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Base).Position.y < 1.5f);
	const glm::mat4 After = GetRelative();
	for (int32 Column = 0; Column < 4; ++Column)
	{
		CAPTURE(Column);
		CHECK(IsNear(glm::vec3(Before[Column]), glm::vec3(After[Column]), 0.03f));
	}
}

TEST_CASE("A hinge turns around its axis, within its limits")
{
	FJointFixture Fixture;
	const FEntity Arm = Fixture.MakeArm();
	Fixture.Joint(Arm).bLimits = true;
	Fixture.Joint(Arm).LimitMin = -30.0f;
	Fixture.Joint(Arm).LimitMax = 10.0f;
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Joint(Arm).Position == doctest::Approx(-30.0f).epsilon(0.03));
	CHECK(IsNear(Fixture.Transform(Arm).Position,
				 glm::vec3(std::cos(glm::radians(30.0f)), 5.0f - std::sin(glm::radians(30.0f)), 0.0f)));

	// Other limits count at once, also for an arm that has come to rest, and are measured from the same zero.
	Fixture.Joint(Arm).LimitMin = -60.0f;
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Joint(Arm).Position == doctest::Approx(-60.0f).epsilon(0.03));

	// Limits that leave out zero are brought to it, and both zero hold the arm there.
	Fixture.Joint(Arm).LimitMin = 20.0f;
	Fixture.Joint(Arm).LimitMax = -20.0f;
	Fixture.StepSeconds(3.0);
	CHECK(std::abs(Fixture.Joint(Arm).Position) < 1.0f);

	Fixture.Joint(Arm).bLimits = false;
	Fixture.Body(Arm).AngularDamping = 5.0f;
	Fixture.StepSeconds(10.0);
	CHECK(Fixture.Joint(Arm).Position == doctest::Approx(-90.0f).epsilon(0.03));
}

TEST_CASE("A hinge keeps its zero when the body is made again, and gets a new one when the joint moves")
{
	FJointFixture Fixture;
	const FEntity Arm = Fixture.MakeArm();
	Fixture.Joint(Arm).bLimits = true;
	Fixture.Joint(Arm).LimitMin = -30.0f;
	Fixture.StepSeconds(3.0);
	REQUIRE(Fixture.Joint(Arm).Position == doctest::Approx(-30.0f).epsilon(0.03));

	Fixture.Body(Arm).Mass = 5.0f;
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Joint(Arm).Position == doctest::Approx(-30.0f).epsilon(0.03));

	// Without a collider there is no body for a while.
	const FColliderComponent Collider = Fixture.Collider(Arm);
	Fixture.Scene.GetRegistry().RemoveComponent<FColliderComponent>(Arm);
	Fixture.Step();
	Fixture.Scene.GetRegistry().AddComponent<FColliderComponent>(Arm) = Collider;
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Joint(Arm).Position == doctest::Approx(-30.0f).epsilon(0.03));

	Fixture.Joint(Arm).Anchor = glm::vec3(-0.9f, 0.0f, 0.0f);
	Fixture.Step();
	CHECK(std::abs(Fixture.Joint(Arm).Position) < 1.0f);
}

TEST_CASE("A hinge's motor drives it counterclockwise around its axis, as hard as it may")
{
	FJointFixture Fixture;
	Fixture.World->SetGravity(glm::vec3(0.0f));
	const FEntity Wheel = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Wheel");
	FJointComponent& Hinge = Fixture.AddJoint(Wheel, EJointType::Hinge);
	Hinge.bMotor = true;
	Hinge.MotorSpeed = 90.0f;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Joint(Wheel).Position == doctest::Approx(90.0f).epsilon(0.03));
	CHECK(Fixture.Body(Wheel).AngularVelocity.y == doctest::Approx(glm::radians(90.0f)).epsilon(0.01));
	Fixture.Joint(Wheel).MotorSpeed = -90.0f;
	Fixture.StepSeconds(1.0);
	CHECK(std::abs(Fixture.Joint(Wheel).Position) < 5.0f);

	// At speed zero the motor is a brake, if it is strong enough. The arm needs 1 kg * 9.81 m/s2 * 1 m.
	for (const bool bStrong : {false, true})
	{
		CAPTURE(bStrong);
		FJointFixture Braked;
		const FEntity Arm = Braked.MakeArm();
		Braked.Joint(Arm).bMotor = true;
		Braked.Joint(Arm).MotorForce = bStrong ? 15.0f : 5.0f;
		Braked.StepSeconds(0.5);
		CHECK((std::abs(Braked.Joint(Arm).Position) < 1.0f) == bStrong);
		Braked.Joint(Arm).bMotor = false;
		Braked.StepSeconds(0.5);
		CHECK(Braked.Joint(Arm).Position < -30.0f);
	}
}

TEST_CASE("A slider moves along its axis only")
{
	FJointFixture Fixture;
	const FEntity Drawer = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Drawer");
	FJointComponent& Slider = Fixture.AddJoint(Drawer, EJointType::Slider);
	Slider.Axis = glm::vec3(4.0f, 0.0f, 0.0f);
	Slider.bLimits = true;
	Slider.LimitMin = -1.0f;
	Slider.LimitMax = 2.0f;
	Fixture.Step();
	REQUIRE(Fixture.World->AddImpulse(Drawer, glm::vec3(1.0f, 3.0f, 2.0f)));
	REQUIRE(Fixture.World->AddAngularImpulse(Drawer, glm::vec3(1.0f)));
	Fixture.StepSeconds(1.0);
	CHECK(IsNear(Fixture.Transform(Drawer).Position, glm::vec3(1.0f, 5.0f, 0.0f), 0.05f));
	CHECK(Fixture.Joint(Drawer).Position == doctest::Approx(Fixture.Transform(Drawer).Position.x).epsilon(0.01));
	CHECK(std::abs(Fixture.Transform(Drawer).Rotation.w) > 0.999f);
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Joint(Drawer).Position <= 2.02f);

	Fixture.Joint(Drawer).bMotor = true;
	Fixture.Joint(Drawer).MotorSpeed = -1.5f;
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Body(Drawer).LinearVelocity.x == doctest::Approx(-1.5f).epsilon(0.02));
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Joint(Drawer).Position == doctest::Approx(-1.0f).epsilon(0.03));
}

TEST_CASE("A distance joint is a rod, a rope or a spring")
{
	const glm::vec3 Hook(0.0f, 10.0f, 0.0f);
	SUBCASE("A rod keeps its first length")
	{
		FJointFixture Fixture;
		const FEntity Box = Fixture.MakeBox(glm::vec3(2.0f, 10.0f, 0.0f));
		Fixture.AddJoint(Box, EJointType::Distance).ConnectedAnchor = Hook;
		float Lowest = 10.0f;
		for (int32 Index = 0; Index < 120; ++Index)
		{
			Fixture.Step();
			REQUIRE(Fixture.Joint(Box).Position == doctest::Approx(2.0f).epsilon(0.02));
			REQUIRE(glm::distance(Fixture.Transform(Box).Position, Hook) == doctest::Approx(2.0f).epsilon(0.02));
			Lowest = std::min(Lowest, Fixture.Transform(Box).Position.y);
		}
		CHECK(Lowest == doctest::Approx(8.0f).epsilon(0.01));
	}
	SUBCASE("A rope is slack until it is stretched")
	{
		FJointFixture Fixture;
		const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 9.0f, 0.0f));
		FJointComponent& Rope = Fixture.AddJoint(Box, EJointType::Distance);
		Rope.ConnectedAnchor = Hook;
		Rope.bLimits = true;
		Rope.LimitMax = 3.0f;
		// Falling one metre from rest.
		Fixture.StepSeconds(0.4);
		CHECK(Fixture.Body(Box).LinearVelocity.y == doctest::Approx(-9.81f * 0.4f).epsilon(0.01));
		Fixture.StepSeconds(3.0);
		CHECK(Fixture.Joint(Box).Position == doctest::Approx(3.0f).epsilon(0.02));
	}
	SUBCASE("A spring gives way to a load")
	{
		FJointFixture Fixture;
		const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 8.0f, 0.0f));
		FJointComponent& Spring = Fixture.AddJoint(Box, EJointType::Distance);
		Spring.ConnectedAnchor = Hook;
		Spring.SpringFrequency = 1.0f;
		Spring.SpringDamping = 0.7f;
		Fixture.StepSeconds(6.0);
		// A spring that swings f times a second gives way by g / (2 pi f)^2.
		const float Sag = 9.81f / (4.0f * glm::pi<float>() * glm::pi<float>());
		CHECK(Fixture.Joint(Box).Position == doctest::Approx(2.0f + Sag).epsilon(0.01));
	}
}

TEST_CASE("Joints go with what they hold")
{
	FJointFixture Fixture;
	const FEntity Anchor = Fixture.MakeStaticBox("Anchor", glm::vec3(0.0f, 8.0f, 0.0f), glm::vec3(0.2f, 0.2f, 0.2f));
	const auto Hang = [&](float X)
	{
		const FEntity Box = Fixture.MakeBox(glm::vec3(X, 5.0f, 0.0f));
		Fixture.AddJoint(Box, EJointType::Fixed, Anchor);
		return Box;
	};
	const FEntity Freed = Hang(-5.0f);
	const FEntity Dropped = Hang(5.0f);
	// Long enough to fall asleep.
	Fixture.StepSeconds(4.0);
	REQUIRE(IsNear(Fixture.Transform(Freed).Position, glm::vec3(-5.0f, 5.0f, 0.0f)));
	REQUIRE(IsNear(Fixture.Transform(Dropped).Position, glm::vec3(5.0f, 5.0f, 0.0f)));

	Fixture.Scene.GetRegistry().RemoveComponent<FJointComponent>(Freed);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Transform(Freed).Position.y < 4.0f);
	CHECK(Fixture.Transform(Dropped).Position.y > 4.9f);

	// What held it is gone: it falls, and that is nothing to warn about.
	FWarningCapture Warnings;
	Fixture.Scene.DestroyEntity(Anchor);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Transform(Dropped).Position.y < 4.0f);
	CHECK(Warnings.Messages.empty());

	// Back to the world, and then gone as a whole.
	Fixture.Joint(Dropped).Connected = NullEntity;
	Fixture.Step();
	const float Caught = Fixture.Transform(Dropped).Position.y;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Dropped).Position.y == doctest::Approx(Caught).epsilon(0.02));
	Fixture.Scene.DestroyEntity(Dropped);
	Fixture.StepSeconds(0.1);
	CHECK(Fixture.World->GetNumBodies() == 1);
}

TEST_CASE("Joints that hold nothing say why, once, and work when that is mended")
{
	FJointFixture Fixture;
	FWarningCapture Warnings;
	const FEntity Bodiless = Fixture.Scene.CreateEntity("Bodiless");
	Fixture.AddJoint(Bodiless, EJointType::Fixed);
	const FEntity Box = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f));
	Fixture.AddJoint(Box, EJointType::Hinge, Bodiless);
	const FEntity Selfish = Fixture.MakeBox(glm::vec3(5.0f, 5.0f, 0.0f), "Selfish");
	Fixture.AddJoint(Selfish, EJointType::Ball, Selfish);
	Fixture.Step(3);
	std::sort(Warnings.Messages.begin(), Warnings.Messages.end());
	CHECK(Warnings.Messages ==
		  std::vector<std::string>{
			  "The joint of 'Bodiless' holds nothing: neither its entity nor a parent of it has a physics body",
			  "The joint of 'Box' holds nothing: 'Bodiless', which it is connected to, has no physics body",
			  "The joint of 'Selfish' holds nothing: it is connected to its own body"});
	Warnings.Messages.clear();

	// Another reason is another message.
	Fixture.Joint(Box).Connected = NullEntity;
	Fixture.Joint(Box).Axis = glm::vec3(0.0f);
	Fixture.Step(3);
	CHECK(Warnings.TakeOnly("The joint of 'Box' holds nothing: its Axis has no direction"));

	Fixture.Joint(Box).Axis = glm::vec3(0.0f, 1.0f, 0.0f);
	Fixture.Body(Box).LinearVelocity = glm::vec3(0.0f);
	Fixture.Step();
	const float Height = Fixture.Transform(Box).Position.y;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(Height).epsilon(0.01));
	CHECK(Warnings.Messages.empty());
}

TEST_CASE("Joined bodies do not collide with each other unless asked to")
{
	FJointFixture Fixture;
	Fixture.World->SetGravity(glm::vec3(0.0f));
	const FEntity Frame = Fixture.MakeStaticBox("Frame", glm::vec3(0.0f), glm::vec3(0.5f));
	const FEntity Door = Fixture.MakeBox(glm::vec3(0.9f, 0.0f, 0.0f), "Door");
	const FEntity Other = Fixture.MakeBox(glm::vec3(1.8f, 0.0f, 0.0f), "Other");
	Fixture.Collider(Other).bIsTrigger = true;
	Fixture.AddJoint(Door, EJointType::Ball, Frame).Anchor = glm::vec3(-0.5f, 0.0f, 0.0f);
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Fixture.Step();
		CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Frame, Door));
		// Others are none of the joint's business.
		CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Other, Door) == (Index == 0));
	}
	CHECK(IsNear(Fixture.Transform(Door).Position, glm::vec3(0.9f, 0.0f, 0.0f), 0.001f));

	Fixture.Joint(Door).bCollideConnected = true;
	Fixture.Step();
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Frame, Door));
	Fixture.Joint(Door).bCollideConnected = false;
	Fixture.Step();
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Frame, Door));

	// Once the joint is gone they are two bodies like any others.
	Fixture.Scene.GetRegistry().RemoveComponent<FJointComponent>(Door);
	Fixture.Step();
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Frame, Door));
}

TEST_CASE("Child entities give a body several joints")
{
	FJointFixture Fixture;
	const FEntity Plank = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Plank");
	Fixture.Transform(Plank).Scale = glm::vec3(4.0f, 0.2f, 1.0f);
	std::vector<FEntity> Ends;
	for (const float Side : {-0.5f, 0.5f})
	{
		const FEntity End = Fixture.Scene.CreateEntity("End");
		Fixture.Scene.SetParent(End, Plank);
		Fixture.Transform(End).Position = glm::vec3(Side, 0.0f, 0.0f);
		Fixture.AddJoint(End, EJointType::Ball);
		Ends.push_back(End);
	}
	Fixture.StepSeconds(2.0);
	CHECK(IsNear(Fixture.Transform(Plank).Position, glm::vec3(0.0f, 5.0f, 0.0f)));

	// With one end free it hangs from the other, which is two metres from the middle.
	Fixture.Scene.DestroyEntity(Ends[0]);
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Fixture.Step();
		REQUIRE(IsNear(Fixture.PointOf(Ends[1], glm::vec3(0.0f)), glm::vec3(2.0f, 5.0f, 0.0f), 0.04f));
	}
	CHECK(Fixture.Transform(Plank).Position.y < 4.0f);

	// The connected entity may be a part of a body too.
	const FEntity Weight = Fixture.MakeBox(glm::vec3(10.0f, 5.0f, 0.0f), "Weight");
	const FEntity Beam = Fixture.MakeStaticBox("Beam", glm::vec3(10.0f, 8.0f, 0.0f), glm::vec3(0.5f));
	const FEntity Hook = Fixture.Scene.CreateEntity("Hook");
	Fixture.Scene.SetParent(Hook, Beam);
	Fixture.Transform(Hook).Position = glm::vec3(0.0f, -1.0f, 0.0f);
	Fixture.AddJoint(Weight, EJointType::Distance, Hook);
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Joint(Weight).Position == doctest::Approx(2.0f).epsilon(0.01));
	CHECK(IsNear(Fixture.Transform(Weight).Position, glm::vec3(10.0f, 5.0f, 0.0f)));
}

TEST_CASE("Anchors are in the space of the entity, whatever its scale, rotation and centre of mass")
{
	FJointFixture Fixture;
	const FEntity Box = Fixture.MakeBox(glm::vec3(3.0f, 5.0f, 1.0f));
	Fixture.Transform(Box).Scale = glm::vec3(2.0f, 0.5f, 1.0f);
	Fixture.Transform(Box).Rotation = glm::angleAxis(glm::radians(35.0f), glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
	Fixture.Collider(Box).Offset = glm::vec3(0.3f, 0.4f, 0.0f);
	const glm::vec3 Anchor(-0.5f, 0.5f, 0.25f);
	Fixture.AddJoint(Box, EJointType::Ball).Anchor = Anchor;
	const glm::vec3 Pivot = Fixture.PointOf(Box, Anchor);
	const glm::vec3 Start = Fixture.Transform(Box).Position;
	for (int32 Index = 0; Index < 120; ++Index)
	{
		Fixture.Step();
		REQUIRE(IsNear(Fixture.PointOf(Box, Anchor), Pivot));
	}
	CHECK_FALSE(IsNear(Fixture.Transform(Box).Position, Start, 0.2f));
}

TEST_CASE("A joint breaks when more pulls at it than it bears")
{
	FJointFixture Fixture;
	const FEntity Lamp = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Lamp");
	Fixture.Body(Lamp).Mass = 2.0f;
	FJointComponent& Hook = Fixture.AddJoint(Lamp, EJointType::Ball);
	Hook.Anchor = glm::vec3(0.0f, 0.5f, 0.0f);
	// It weighs 19.6 N.
	Hook.BreakForce = 25.0f;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Lamp).Position.y == doctest::Approx(5.0f).epsilon(0.01));
	CHECK_FALSE(Fixture.Joint(Lamp).bBroken);
	CHECK(Fixture.World->GetJointBreakEvents().empty());

	// Ten newtons more are too much.
	Fixture.World->AddForce(Lamp, glm::vec3(0.0f, -10.0f, 0.0f));
	Fixture.Step();
	REQUIRE(Fixture.World->GetJointBreakEvents().size() == 1);
	const FJointBreakEvent Event = Fixture.World->GetJointBreakEvents()[0];
	CHECK(Event.Joint == Lamp);
	CHECK(Event.EntityA == Lamp);
	CHECK(Event.EntityB.IsNull());
	CHECK(Event.Load == doctest::Approx(29.6f).epsilon(0.05));
	CHECK(Fixture.Joint(Lamp).bBroken);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.World->GetJointBreakEvents().empty());
	const float Height = Fixture.Transform(Lamp).Position.y;
	CHECK(Height < 4.0f);

	// Mended, it holds the lamp where that is now.
	Fixture.Joint(Lamp).bBroken = false;
	Fixture.Joint(Lamp).BreakForce = 0.0f;
	Fixture.Body(Lamp).LinearVelocity = glm::vec3(0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Lamp).Position.y == doctest::Approx(Height).epsilon(0.02));
	Fixture.World->AddForce(Lamp, glm::vec3(0.0f, -10000.0f, 0.0f));
	Fixture.Step();
	CHECK_FALSE(Fixture.Joint(Lamp).bBroken);
}

TEST_CASE("Joints break when they are twisted, each kind at what it holds")
{
	for (const EJointType Type : {EJointType::Fixed, EJointType::Hinge, EJointType::Slider})
	{
		CAPTURE(static_cast<int32>(Type));
		FJointFixture Fixture;
		const FEntity Sign = Fixture.MakeBox(glm::vec3(0.0f, 5.0f, 0.0f), "Sign");
		Fixture.Body(Sign).GravityScale = 0.0f;
		// What turns around X is not what a hinge around Z lets go round.
		FJointComponent& Joint = Fixture.AddJoint(Sign, Type);
		Joint.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
		Joint.BreakTorque = 10.0f;
		Joint.BreakForce = 1000.0f;
		for (int32 Step = 0; Step < 10; ++Step)
		{
			Fixture.World->AddTorque(Sign, glm::vec3(8.0f, 0.0f, 0.0f));
			Fixture.Step();
		}
		CHECK_FALSE(Fixture.Joint(Sign).bBroken);
		Fixture.World->AddTorque(Sign, glm::vec3(12.0f, 0.0f, 0.0f));
		Fixture.Step();
		CHECK(Fixture.Joint(Sign).bBroken);
		REQUIRE(Fixture.World->GetJointBreakEvents().size() == 1);
		CHECK(Fixture.World->GetJointBreakEvents()[0].Load == doctest::Approx(12.0f).epsilon(0.05));
	}
}

TEST_CASE("A door torn past its stop breaks its hinge, and its motor does not")
{
	FJointFixture Fixture;
	const FEntity Arm = Fixture.MakeArm();
	Fixture.Body(Arm).GravityScale = 0.0f;
	FJointComponent& Hinge = Fixture.Joint(Arm);
	Hinge.BreakTorque = 20.0f;
	Hinge.bMotor = true;
	Hinge.MotorSpeed = 90.0f;
	Hinge.MotorForce = 1000.0f;
	Fixture.StepSeconds(0.5);
	CHECK_FALSE(Fixture.Joint(Arm).bBroken);
	Fixture.Joint(Arm).bMotor = false;
	Fixture.Joint(Arm).bLimits = true;
	Fixture.Joint(Arm).LimitMin = -180.0f;
	Fixture.Joint(Arm).LimitMax = 90.0f;
	Fixture.Body(Arm).AngularVelocity = glm::vec3(0.0f, 0.0f, 20.0f);
	Fixture.StepSeconds(0.5);
	CHECK(Fixture.Joint(Arm).bBroken);
}

TEST_CASE("Ropes snap, and joints on entities below the body say whose they were")
{
	FJointFixture Fixture;
	const FEntity Beam = Fixture.MakeStaticBox("Beam", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(1.0f, 0.1f, 1.0f));
	const FEntity Crate = Fixture.MakeBox(glm::vec3(0.0f, 8.0f, 0.0f), "Crate");
	const FEntity Rope = Fixture.Scene.CreateEntity("Rope");
	REQUIRE(Fixture.Scene.SetParent(Rope, Crate));
	FJointComponent& Joint = Fixture.AddJoint(Rope, EJointType::Distance, Beam);
	Joint.bLimits = true;
	Joint.LimitMax = 3.0f;
	Joint.BreakForce = 100.0f;
	// It falls a metre before the rope is tight, and then there is a jerk.
	Fixture.StepSeconds(0.3);
	CHECK_FALSE(Fixture.Joint(Rope).bBroken);
	bool bHeard = false;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Fixture.Step();
		for (const FJointBreakEvent& Event : Fixture.World->GetJointBreakEvents())
		{
			CHECK_FALSE(bHeard);
			bHeard = true;
			CHECK(Event.Joint == Rope);
			CHECK(Event.EntityA == Crate);
			CHECK(Event.EntityB == Beam);
			CHECK(Event.Load > 100.0f);
		}
	}
	CHECK(bHeard);
	CHECK(Fixture.Transform(Crate).Position.y < 6.0f);
}

TEST_CASE("Chains of joints hold together and follow a kinematic body")
{
	FJointFixture Fixture;
	const FEntity Hand = Fixture.MakeStaticBox("Hand", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.2f));
	Fixture.Body(Hand).Type = EBodyType::Kinematic;
	std::vector<FEntity> Links;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FEntity Link = Fixture.MakeBox(glm::vec3(0.5f + static_cast<float>(Index), 10.0f, 0.0f),
											 ("Link " + std::to_string(Index)).c_str());
		Fixture.Collider(Link).HalfExtents = glm::vec3(0.45f, 0.1f, 0.1f);
		Fixture.Body(Link).AngularDamping = 0.5f;
		Fixture.AddJoint(Link, EJointType::Ball, Links.empty() ? Hand : Links.back()).Anchor =
			glm::vec3(-0.5f, 0.0f, 0.0f);
		Links.push_back(Link);
	}
	const auto GetWorstGap = [&]
	{
		float Worst = glm::distance(Fixture.PointOf(Links[0], glm::vec3(-0.5f, 0.0f, 0.0f)),
									Fixture.PointOf(Hand, glm::vec3(0.0f)));
		for (size_t Index = 1; Index < Links.size(); ++Index)
		{
			Worst = std::max(Worst,
							 glm::distance(Fixture.PointOf(Links[Index], glm::vec3(-0.5f, 0.0f, 0.0f)),
										   Fixture.PointOf(Links[Index - 1], glm::vec3(0.5f, 0.0f, 0.0f))));
		}
		return Worst;
	};
	float Worst = 0.0f;
	float Lowest = 10.0f;
	for (int32 Index = 0; Index < 300; ++Index)
	{
		Fixture.Transform(Hand).Position.x += 0.02f;
		Fixture.Step();
		Worst = std::max(Worst, GetWorstGap());
		Lowest = std::min(Lowest, Fixture.Transform(Links.back()).Position.y);
	}
	// Eight metres of chain that swing through the lowest point.
	CHECK(Lowest < 3.5f);
	CHECK(Worst < 0.15f);
	CHECK(Fixture.Transform(Links.back()).Position.x > 3.0f);
}
