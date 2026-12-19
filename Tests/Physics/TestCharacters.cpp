#include "PhysicsFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

// Characters: what FCharacterComponent walks, climbs, rides, pushes and runs into.

namespace
{
/** How far the entity of a standing character is above its feet. */
constexpr float FeetOffset = 0.9f;

struct FCharacterFixture : FPhysicsFixture
{
	using FPhysicsFixture::FPhysicsFixture;

	/** A person of 1.8 m, 0.6 m wide, with the feet at a point. */
	FEntity MakeCharacter(const glm::vec3& Feet = glm::vec3(0.0f), const char* Name = "Player")
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Transform(Entity).Position = Feet + glm::vec3(0.0f, FeetOffset, 0.0f);
		FColliderComponent& Shape = Scene.GetRegistry().AddComponent<FColliderComponent>(Entity);
		Shape.Shape = EColliderShape::Capsule;
		Shape.HalfExtents = glm::vec3(0.3f, 0.6f, 0.3f);
		Scene.GetRegistry().AddComponent<FCharacterComponent>(Entity);
		return Entity;
	}

	FCharacterComponent& Character(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FCharacterComponent>(Entity);
	}

	glm::vec3 GetFeet(FEntity Entity) const
	{
		return glm::vec3(Scene.GetWorldMatrix(Entity)[3]) - glm::vec3(0.0f, FeetOffset, 0.0f);
	}

	/** A slope that rises towards +X from the line x = 1 on the floor, 8 m long and wide. */
	FEntity MakeSlope(float Degrees)
	{
		const FEntity Slope = MakeStaticBox("Slope", glm::vec3(0.0f), glm::vec3(4.0f, 0.5f, 4.0f));
		const float Angle = glm::radians(Degrees);
		const glm::vec3 Along(std::cos(Angle), std::sin(Angle), 0.0f);
		const glm::vec3 Normal(-Along.y, Along.x, 0.0f);
		Transform(Slope).Rotation = glm::angleAxis(Angle, glm::vec3(0.0f, 0.0f, 1.0f));
		Transform(Slope).Position = glm::vec3(1.0f, 0.0f, 0.0f) + 4.0f * Along - 0.5f * Normal;
		return Slope;
	}

	/** Eight steps towards +X that begin at x = 1, 0.3 m deep. */
	void MakeStairs(float Height)
	{
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const float HalfHeight = 0.5f * Height * static_cast<float>(Index + 1);
			MakeStaticBox("Step",
						  glm::vec3(5.0f + 0.3f * static_cast<float>(Index), HalfHeight, 0.0f),
						  glm::vec3(4.0f, HalfHeight, 2.0f));
		}
	}

	FEntity MakePlatform(const glm::vec3& Position)
	{
		const FEntity Platform = MakeStaticBox("Platform", Position, glm::vec3(2.0f, 0.1f, 2.0f));
		Body(Platform).Type = EBodyType::Kinematic;
		return Platform;
	}
};

bool IsNear(const glm::vec3& A, const glm::vec3& B, float Tolerance = 0.01f)
{
	return glm::distance(A, B) <= Tolerance;
}
} // namespace

TEST_CASE("A character falls, lands on its feet and walks with the velocity it is asked for")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter(glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Step(10);
	CHECK_FALSE(Fixture.Character(Player).bOnGround);
	CHECK(Fixture.Character(Player).Ground.IsNull());
	CHECK(Fixture.Character(Player).Velocity.y == doctest::Approx(-9.81 / 6.0).epsilon(0.001));
	Fixture.Step(50);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f), 0.002f));
	CHECK(Fixture.Character(Player).bOnGround);
	CHECK(Fixture.Character(Player).Ground == Fixture.Floor);
	CHECK(Fixture.Character(Player).Velocity == glm::vec3(0.0f));

	// It takes a moment to get up to speed, keeps going, and ignores what Y is asked for.
	Fixture.Character(Player).Move = glm::vec3(3.0f, 2.0f, -4.0f);
	Fixture.Step();
	CHECK(glm::length(Fixture.Character(Player).Velocity) == doctest::Approx(50.0 / 60.0).epsilon(0.001));
	Fixture.Step(9);
	CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(3.0f, 0.0f, -4.0f), 0.001f));
	const glm::vec3 Before = Fixture.GetFeet(Player);
	Fixture.StepSeconds(1.0);
	CHECK(IsNear(Fixture.GetFeet(Player) - Before, glm::vec3(3.0f, 0.0f, -4.0f)));

	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.Step(10);
	const glm::vec3 Stopped = Fixture.GetFeet(Player);
	Fixture.StepSeconds(1.0);
	CHECK(IsNear(Fixture.GetFeet(Player), Stopped, 0.001f));
	CHECK(Fixture.Character(Player).bOnGround);
}

TEST_CASE("Assigning a character's velocity makes it jump")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(4.0f, 0.0f, 0.0f);
	Fixture.Step(10);
	Fixture.Character(Player).Velocity.y += 5.0f;
	Fixture.Step();
	CHECK_FALSE(Fixture.Character(Player).bOnGround);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Player, Fixture.Floor));
	const float TakeOff = Fixture.GetFeet(Player).x;

	float Highest = 0.0f;
	int32 NumSteps = 1;
	for (; NumSteps < 120 && !Fixture.Character(Player).bOnGround; ++NumSteps)
	{
		Fixture.Step();
		Highest = std::max(Highest, Fixture.GetFeet(Player).y);
	}
	// v^2 / 2g, after 2v / g, and as fast forwards as on the ground.
	CHECK(Highest == doctest::Approx(1.274).epsilon(0.05));
	CHECK(NumSteps == doctest::Approx(61).epsilon(0.05));
	CHECK(Fixture.GetFeet(Player).x - TakeOff == doctest::Approx(4.0f * static_cast<float>(NumSteps - 1) / 60.0f));
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Fixture.Floor));
	CHECK(Fixture.Character(Player).Velocity.x == doctest::Approx(4.0f));

	SUBCASE("A push up that gravity is stronger than does not lift it")
	{
		Fixture.Character(Player).Velocity.y += 0.1f;
		Fixture.Step();
		CHECK(Fixture.Character(Player).bOnGround);
		CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
	}
	SUBCASE("A ceiling ends the jump")
	{
		const glm::vec3 Feet = Fixture.GetFeet(Player);
		Fixture.MakeStaticBox("Ceiling", Feet + glm::vec3(0.0f, 2.4f, 0.0f), glm::vec3(5.0f, 0.1f, 5.0f));
		Fixture.Character(Player).Velocity.y += 10.0f;
		Highest = 0.0f;
		for (int32 Index = 0; Index < 30; ++Index)
		{
			Fixture.Step();
			Highest = std::max(Highest, Fixture.GetFeet(Player).y);
		}
		CHECK(Highest < 0.501f);
		CHECK(Highest > 0.45f);
		// It fell from there at once, instead of waiting for the jump to be over.
		CHECK(Fixture.Character(Player).bOnGround);
	}
}

TEST_CASE("A character walks up and down slopes at its speed and stands still on them")
{
	FCharacterFixture Fixture;
	const FEntity Slope = Fixture.MakeSlope(40.0f);
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(0.8);
	CHECK(Fixture.Character(Player).Ground == Slope);
	const glm::vec3 Uphill = 3.0f * glm::vec3(std::cos(glm::radians(40.0f)), std::sin(glm::radians(40.0f)), 0.0f);
	CHECK(IsNear(Fixture.Character(Player).Velocity, Uphill, 0.01f));
	glm::vec3 Before = Fixture.GetFeet(Player);
	Fixture.StepSeconds(0.5);
	CHECK(IsNear(Fixture.GetFeet(Player) - Before, Uphill * 0.5f));

	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.Step(10);
	Before = Fixture.GetFeet(Player);
	Fixture.StepSeconds(3.0);
	CHECK(IsNear(Fixture.GetFeet(Player), Before, 0.001f));

	Fixture.Character(Player).Move = glm::vec3(-3.0f, 0.0f, 0.0f);
	Fixture.Step(10);
	Before = Fixture.GetFeet(Player);
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Fixture.Step();
		CHECK(Fixture.Character(Player).bOnGround);
	}
	CHECK(IsNear(Fixture.GetFeet(Player) - Before, Uphill * -0.5f));
}

TEST_CASE("A character stays on the ground at the top of a slope")
{
	FCharacterFixture Fixture(false);
	Fixture.MakeSlope(30.0f);
	// Level ground from where the slope ends.
	const float Angle = glm::radians(30.0f);
	const glm::vec3 Top(1.0f + 8.0f * std::cos(Angle), 8.0f * std::sin(Angle), 0.0f);
	Fixture.MakeStaticBox("Top", Top + glm::vec3(3.0f, -0.5f, 0.0f), glm::vec3(3.0f, 0.5f, 3.0f));
	const FEntity Player = Fixture.MakeCharacter(Top + glm::vec3(-1.5f, -0.85f, 0.0f));
	Fixture.Character(Player).Move = glm::vec3(6.0f, 0.0f, 0.0f);
	Fixture.Step(3);
	float Highest = 0.0f;
	for (int32 Index = 0; Index < 45; ++Index)
	{
		Fixture.Step();
		CHECK(Fixture.Character(Player).bOnGround);
		Highest = std::max(Highest, Fixture.GetFeet(Player).y);
	}
	CHECK(Fixture.GetFeet(Player).x > Top.x + 1.0f);
	CHECK(Highest < Top.y + 0.01f);
}

TEST_CASE("Slopes steeper than MaxSlope are no ground")
{
	FCharacterFixture Fixture;
	Fixture.MakeSlope(60.0f);

	SUBCASE("It does not walk up")
	{
		const FEntity Player = Fixture.MakeCharacter();
		Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
		Fixture.StepSeconds(2.0);
		CHECK(Fixture.GetFeet(Player).y < 0.05f);
		CHECK(Fixture.GetFeet(Player).x < 1.0f);
		CHECK(std::abs(Fixture.Character(Player).Velocity.x) < 0.01f);

		// What is too steep can change.
		Fixture.Character(Player).MaxSlope = 65.0f;
		Fixture.StepSeconds(1.0);
		CHECK(Fixture.GetFeet(Player).y > 2.0f);
		CHECK(Fixture.Character(Player).bOnGround);
	}
	SUBCASE("It slides down")
	{
		const FEntity Player = Fixture.MakeCharacter(glm::vec3(3.0f, 4.0f, 0.0f));
		Fixture.Step(20);
		CHECK_FALSE(Fixture.Character(Player).bOnGround);
		CHECK(Fixture.Character(Player).Velocity.x < -0.5f);
		Fixture.StepSeconds(2.0);
		CHECK(Fixture.Character(Player).Ground == Fixture.Floor);
		CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
	}
}

TEST_CASE("A character walks up and down steps without losing the ground")
{
	FCharacterFixture Fixture;
	Fixture.MakeStairs(0.2f);
	const FEntity Player = Fixture.MakeCharacter();
	for (const float Speed : {1.5f, 5.0f})
	{
		CAPTURE(Speed);
		Fixture.Character(Player).Move = glm::vec3(Speed, 0.0f, 0.0f);
		int32 NumSteps = 0;
		while (Fixture.GetFeet(Player).x < 4.0f && NumSteps < 600)
		{
			Fixture.Step();
			++NumSteps;
			REQUIRE(Fixture.Character(Player).bOnGround);
		}
		CHECK(Fixture.GetFeet(Player).y == doctest::Approx(1.6f).epsilon(0.002));
		// No slower than up a slope of the same size, and no faster than on the level.
		CHECK(static_cast<float>(NumSteps) / 60.0f < 4.0f * 1.35f / Speed);
		CHECK(static_cast<float>(NumSteps) / 60.0f > 4.0f / Speed);

		Fixture.Character(Player).Move = glm::vec3(-Speed, 0.0f, 0.0f);
		for (NumSteps = 0; Fixture.GetFeet(Player).x > 0.0f && NumSteps < 600; ++NumSteps)
		{
			Fixture.Step();
			REQUIRE(Fixture.Character(Player).bOnGround);
		}
		CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
	}
}

TEST_CASE("Steps higher than StepHeight are walls, and cliffs")
{
	FCharacterFixture Fixture;
	Fixture.MakeStairs(0.45f);
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.GetFeet(Player).y < 0.05f);
	CHECK(Fixture.GetFeet(Player).x < 0.75f);

	Fixture.Character(Player).StepHeight = 0.45f;
	Fixture.StepSeconds(2.5);
	CHECK(Fixture.GetFeet(Player).y == doctest::Approx(3.6f).epsilon(0.002));

	// With a lower limit it falls down the same steps.
	Fixture.Character(Player).StepHeight = 0.0f;
	Fixture.Character(Player).Move = glm::vec3(-3.0f, 0.0f, 0.0f);
	bool bFell = false;
	for (int32 Index = 0; Index < 180; ++Index)
	{
		Fixture.Step();
		bFell = bFell || !Fixture.Character(Player).bOnGround;
	}
	CHECK(bFell);
	CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
}

TEST_CASE("Walls stop a character, or it slides along them")
{
	FCharacterFixture Fixture;
	const FEntity Wall = Fixture.MakeStaticBox("Wall", glm::vec3(2.0f, 1.0f, 0.0f), glm::vec3(0.5f, 1.0f, 10.0f));
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(4.0f, 0.0f, 3.0f);
	bool bTouched = false;
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Fixture.Step();
		bTouched = bTouched || HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Wall);
	}
	CHECK(bTouched);
	// The wall's face is at x = 1.5, and the character keeps a hand's width of 2 cm to walls.
	CHECK(Fixture.GetFeet(Player).x == doctest::Approx(1.18f).epsilon(0.005));
	CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(0.0f, 0.0f, 3.0f), 0.01f));
	const glm::vec3 Before = Fixture.GetFeet(Player);
	Fixture.StepSeconds(1.0);
	CHECK(IsNear(Fixture.GetFeet(Player) - Before, glm::vec3(0.0f, 0.0f, 3.0f), 0.02f));

	// Into a corner.
	Fixture.MakeStaticBox(
		"Other Wall", Fixture.GetFeet(Player) + glm::vec3(0.0f, 1.0f, 2.0f), glm::vec3(5.0f, 1.0f, 0.5f));
	Fixture.StepSeconds(1.0);
	CHECK(glm::length(Fixture.Character(Player).Velocity) < 0.01f);
	CHECK(Fixture.Character(Player).bOnGround);
}

TEST_CASE("A character in the air is steered less, and keeps the speed it left the ground with")
{
	FCharacterFixture Fixture(false);
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Velocity = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.Character(Player).AirAcceleration = 0.0f;
	Fixture.Step(30);
	CHECK(Fixture.Character(Player).Velocity.x == doctest::Approx(3.0f));
	Fixture.Character(Player).AirAcceleration = 6.0f;
	Fixture.Character(Player).Move = glm::vec3(0.0f, 0.0f, 10.0f);
	Fixture.Step(15);
	CHECK(glm::distance(Fixture.Character(Player).Velocity * glm::vec3(1.0f, 0.0f, 1.0f),
						glm::vec3(3.0f, 0.0f, 0.0f)) == doctest::Approx(1.5f).epsilon(0.01));
}

TEST_CASE("A character rides platforms")
{
	FCharacterFixture Fixture(false);
	const FEntity Platform = Fixture.MakePlatform(glm::vec3(0.0f, -0.1f, 0.0f));
	const FEntity Player = Fixture.MakeCharacter(glm::vec3(1.0f, 0.0f, 0.0f));
	Fixture.Step(5);
	REQUIRE(Fixture.Character(Player).Ground == Platform);

	SUBCASE("Up, down and sideways")
	{
		for (const glm::vec3& Way :
			 {glm::vec3(3.0f, 0.0f, 1.0f), glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(0.5f, -4.0f, 0.0f)})
		{
			CAPTURE(Way.y);
			for (int32 Index = 0; Index < 60; ++Index)
			{
				Fixture.Transform(Platform).Position += Way / 60.0f;
				Fixture.Step();
				REQUIRE(Fixture.Character(Player).bOnGround);
				REQUIRE(IsNear(Fixture.GetFeet(Player) - Fixture.Transform(Platform).Position,
							   glm::vec3(1.0f, 0.1f, 0.0f),
							   0.02f));
			}
			CHECK(IsNear(Fixture.Character(Player).Velocity, Way, 0.05f));
		}
		Fixture.Step(2);
		CHECK(glm::length(Fixture.Character(Player).Velocity) < 0.01f);
	}
	SUBCASE("Around")
	{
		for (int32 Index = 0; Index < 60; ++Index)
		{
			Fixture.Transform(Platform).Rotation =
				glm::angleAxis(glm::radians(1.5f * static_cast<float>(Index + 1)), glm::vec3(0.0f, 1.0f, 0.0f));
			Fixture.Step();
		}
		// A quarter turn takes +X to -Z. Where it faces stays its own business.
		CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f, 0.0f, -1.0f), 0.02f));
		CHECK(Fixture.Transform(Player).Rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	}
	SUBCASE("Walking on it, and jumping from it")
	{
		Fixture.Character(Player).Move = glm::vec3(0.0f, 0.0f, 1.0f);
		for (int32 Index = 0; Index < 60; ++Index)
		{
			Fixture.Transform(Platform).Position.x += 5.0f / 60.0f;
			Fixture.Step();
		}
		CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(5.0f, 0.0f, 1.0f), 0.02f));
		CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(6.0f, 0.0f, 1.0f), 0.05f));

		Fixture.Character(Player).Move = glm::vec3(0.0f);
		Fixture.Character(Player).Velocity.y += 4.0f;
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Fixture.Transform(Platform).Position.x += 5.0f / 60.0f;
			Fixture.Step();
			REQUIRE_FALSE(Fixture.Character(Player).bOnGround);
		}
		// It stays above the platform it jumped from, as in a train.
		CHECK(Fixture.GetFeet(Player).x - Fixture.Transform(Platform).Position.x ==
			  doctest::Approx(1.0f).epsilon(0.03));
	}
	SUBCASE("Walking on it while it goes down")
	{
		Fixture.Character(Player).Move = glm::vec3(-1.0f, 0.0f, 0.0f);
		for (int32 Index = 0; Index < 60; ++Index)
		{
			Fixture.Transform(Platform).Position.y -= 6.0f / 60.0f;
			Fixture.Step();
			REQUIRE(Fixture.Character(Player).bOnGround);
		}
		CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f, -6.0f, 0.0f), 0.05f));
		CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(-1.0f, -6.0f, 0.0f), 0.01f));
	}
	SUBCASE("It falls when the platform goes away")
	{
		Fixture.Scene.DestroyEntity(Platform);
		Fixture.Step(2);
		CHECK_FALSE(Fixture.Character(Player).bOnGround);
		CHECK(Fixture.Character(Player).Ground.IsNull());
		Fixture.Step(30);
		CHECK(Fixture.GetFeet(Player).y < -1.0f);
	}
}

TEST_CASE("Touching what a character rides begins and ends once")
{
	FCharacterFixture Fixture(false);
	const FEntity Left = Fixture.MakePlatform(glm::vec3(0.0f, -0.1f, 0.0f));
	const FEntity Right = Fixture.MakePlatform(glm::vec3(4.0f, -0.1f, 0.0f));
	const FEntity Player = Fixture.MakeCharacter(glm::vec3(1.0f, 0.0f, 0.0f));
	Fixture.Step();
	std::vector<FCollisionEvent> Events = Fixture.World->GetCollisionEvents();
	Fixture.Character(Player).Move = glm::vec3(2.0f, 0.0f, 0.0f);
	for (int32 Index = 0; Index < 60; ++Index)
	{
		// Two lifts side by side, on their way down.
		Fixture.Transform(Left).Position.y -= 3.0f / 60.0f;
		Fixture.Transform(Right).Position.y -= 3.0f / 60.0f;
		Fixture.Step();
		REQUIRE(Fixture.Character(Player).bOnGround);
		const std::vector<FCollisionEvent>& New = Fixture.World->GetCollisionEvents();
		Events.insert(Events.end(), New.begin(), New.end());
	}
	CHECK(Fixture.Character(Player).Ground == Right);
	REQUIRE(Events.size() == 3);
	CHECK(HasEvent({Events[0]}, ECollisionEventType::Begin, Player, Left));
	CHECK(HasEvent({Events[1]}, ECollisionEventType::Begin, Player, Right));
	CHECK(HasEvent({Events[2]}, ECollisionEventType::End, Player, Left));
}

TEST_CASE("Kinematic bodies push a character out of their way, dynamic ones do not")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Step(5);

	SUBCASE("A piston")
	{
		const FEntity Piston =
			Fixture.MakeStaticBox("Piston", glm::vec3(-2.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.5f, 1.0f));
		Fixture.Body(Piston).Type = EBodyType::Kinematic;
		for (int32 Index = 0; Index < 60; ++Index)
		{
			Fixture.Transform(Piston).Position.x += 2.0f / 60.0f;
			Fixture.Step();
		}
		// Its face is at x = 1 now.
		CHECK(Fixture.GetFeet(Player).x > 1.3f);
		CHECK(Fixture.GetFeet(Player).x < 1.4f);
	}
	SUBCASE("A ball")
	{
		const FEntity Ball = Fixture.MakeBox(glm::vec3(-3.0f, 1.0f, 0.0f), "Ball");
		Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
		Fixture.Collider(Ball).HalfExtents = glm::vec3(0.2f);
		Fixture.Collider(Ball).Restitution = 0.5f;
		Fixture.Body(Ball).LinearVelocity = glm::vec3(20.0f, 0.0f, 0.0f);
		bool bHit = false;
		for (int32 Index = 0; Index < 30; ++Index)
		{
			Fixture.Step();
			bHit = bHit || HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Ball);
		}
		CHECK(bHit);
		CHECK(Fixture.Body(Ball).LinearVelocity.x < -5.0f);
		CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f), 0.001f));
	}
}

TEST_CASE("A character pushes dynamic bodies as hard as it can")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	const FEntity Crate = Fixture.MakeBox(glm::vec3(1.5f, 0.5f, 0.0f), "Crate");
	Fixture.Body(Crate).Mass = 20.0f;
	Fixture.Character(Player).Move = glm::vec3(2.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(2.0);
	// It needs about 100 N to overcome the friction.
	CHECK(Fixture.Transform(Crate).Position.x > 3.0f);
	CHECK(Fixture.GetFeet(Player).x > 2.0f);

	Fixture.Character(Player).PushForce = 50.0f;
	Fixture.StepSeconds(1.5);
	const float Stuck = Fixture.Transform(Crate).Position.x;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Crate).Position.x == doctest::Approx(Stuck).epsilon(0.002));
	CHECK(std::abs(Fixture.Character(Player).Velocity.x) < 0.05f);

	// It can stand on it, and weighs on it.
	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.Transform(Player).Position = Fixture.Transform(Crate).Position + glm::vec3(0.0f, 0.5f + FeetOffset, 0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Character(Player).Ground == Crate);
	CHECK(Fixture.GetFeet(Player).y == doctest::Approx(1.0f).epsilon(0.02));
}

TEST_CASE("A character's weight tips a seesaw")
{
	FCharacterFixture Fixture(false);
	const FEntity Plank = Fixture.MakeBox(glm::vec3(0.0f, -0.1f, 0.0f), "Plank");
	Fixture.Collider(Plank).HalfExtents = glm::vec3(3.0f, 0.1f, 1.0f);
	Fixture.Body(Plank).Mass = 30.0f;
	FJointComponent& Hinge = Fixture.Scene.GetRegistry().AddComponent<FJointComponent>(Plank);
	Hinge.Type = EJointType::Hinge;
	Hinge.Axis = glm::vec3(0.0f, 0.0f, 1.0f);
	const FEntity Player = Fixture.MakeCharacter(glm::vec3(2.0f, 0.0f, 0.0f));
	Fixture.Step(30);
	CHECK(Fixture.Scene.GetRegistry().GetComponent<FJointComponent>(Plank).Position < -5.0f);
	CHECK(Fixture.Character(Player).Ground == Plank);
}

TEST_CASE("Impulses and forces move a character by its mass")
{
	FCharacterFixture Fixture(false);
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Mass = 50.0f;
	Fixture.Character(Player).GravityScale = 0.0f;
	Fixture.Character(Player).Acceleration = 0.0f;
	Fixture.Step();
	CHECK(Fixture.World->AddImpulse(Player, glm::vec3(100.0f, 0.0f, 0.0f)));
	Fixture.Step();
	CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(2.0f, 0.0f, 0.0f), 1e-4f));
	for (int32 Index = 0; Index < 60; ++Index)
	{
		CHECK(Fixture.World->AddForce(Player, glm::vec3(0.0f, 150.0f, 0.0f)));
		Fixture.Step();
	}
	CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(2.0f, 3.0f, 0.0f), 1e-3f));
	Fixture.Step();
	CHECK(IsNear(Fixture.Character(Player).Velocity, glm::vec3(2.0f, 3.0f, 0.0f), 1e-3f));
	// Nothing turns it but gameplay.
	CHECK_FALSE(Fixture.World->AddTorque(Player, glm::vec3(1.0f)));
	CHECK_FALSE(Fixture.World->AddAngularImpulse(Player, glm::vec3(1.0f)));
}

TEST_CASE("Without gravity a character flies")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Step(5);
	Fixture.Character(Player).GravityScale = 0.0f;
	Fixture.Character(Player).Move = glm::vec3(1.0f, 2.0f, 0.0f);
	Fixture.StepSeconds(1.0);
	CHECK_FALSE(Fixture.Character(Player).bOnGround);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(1.0f, 2.0f, 0.0f), 0.1f));
	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.GetFeet(Player).y > 1.9f);

	// And falls up where gravity does.
	Fixture.Character(Player).GravityScale = 1.0f;
	Fixture.World->SetGravity(glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Character(Player).Velocity.y == doctest::Approx(1.0f).epsilon(0.01));
	Fixture.World->SetGravity(glm::vec3(0.0f, -10.0f, 0.0f));
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.Character(Player).Ground == Fixture.Floor);
}

TEST_CASE("Moving a character's entity teleports it, and turning it is left to gameplay")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(1.0f, 0.0f, 0.0f);
	Fixture.Step(10);
	const glm::quat Facing = glm::angleAxis(glm::radians(70.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Transform(Player).Position = glm::vec3(5.0f, FeetOffset, 5.0f);
	Fixture.Transform(Player).Rotation = Facing;
	Fixture.Step();
	// It arrives on the ground, still walking.
	CHECK(Fixture.Character(Player).bOnGround);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(5.0f + 1.0f / 60.0f, 0.0f, 5.0f), 0.002f));
	Fixture.Step(60);
	CHECK(Fixture.Transform(Player).Rotation == Facing);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(6.0f + 1.0f / 60.0f, 0.0f, 5.0f), 0.005f));

	Fixture.Transform(Player).Position.y += 3.0f;
	Fixture.Step();
	CHECK_FALSE(Fixture.Character(Player).bOnGround);
}

TEST_CASE("Teleporting a character ends what it touched")
{
	FCharacterFixture Fixture;
	const FEntity Wall = Fixture.MakeStaticBox("Wall", glm::vec3(1.0f, 1.0f, 0.0f), glm::vec3(0.5f, 1.0f, 5.0f));
	const FEntity Other = Fixture.MakeStaticBox("Other", glm::vec3(-9.0f, 1.0f, 0.0f), glm::vec3(0.5f, 1.0f, 5.0f));
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(2.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(0.5);
	// From one wall to another, on the same floor.
	Fixture.Transform(Player).Position = glm::vec3(-8.19f, FeetOffset, 0.0f);
	Fixture.Character(Player).Move = glm::vec3(-2.0f, 0.0f, 0.0f);
	std::vector<FCollisionEvent> Events;
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Fixture.Step();
		const std::vector<FCollisionEvent>& New = Fixture.World->GetCollisionEvents();
		Events.insert(Events.end(), New.begin(), New.end());
	}
	CHECK(Events.size() == 2);
	CHECK(HasEvent(Events, ECollisionEventType::End, Player, Wall));
	CHECK(HasEvent(Events, ECollisionEventType::Begin, Player, Other));

	// Nor does it still touch what it left behind when it is gone.
	Fixture.Scene.DestroyEntity(Player);
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().size() == 2);
	CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Player, Wall));
}

TEST_CASE("Characters in the space of a parent walk in the world")
{
	FCharacterFixture Fixture;
	const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
	Fixture.Transform(Parent).Position = glm::vec3(2.0f, 1.0f, 0.0f);
	Fixture.Transform(Parent).Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Transform(Parent).Scale = glm::vec3(2.0f);
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Scene.SetParent(Player, Parent);
	Fixture.Transform(Player).Position = glm::vec3(0.0f, -0.05f, 0.0f);
	Fixture.Transform(Player).Scale = glm::vec3(0.5f);
	Fixture.Step(5);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(2.0f, 0.0f, 0.0f), 0.002f));
	CHECK(Fixture.Character(Player).bOnGround);
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.Step(60);
	CHECK(Fixture.GetFeet(Player).x == doctest::Approx(4.9f).epsilon(0.02));
	CHECK(std::abs(Fixture.GetFeet(Player).z) < 0.002f);
	// What is +X in the world is +Z in the parent's space, half as long.
	CHECK(Fixture.Transform(Player).Position.z ==
		  doctest::Approx(0.5f * (Fixture.GetFeet(Player).x - 2.0f)).epsilon(0.001));
}

TEST_CASE("A character crouches by changing its collider")
{
	FCharacterFixture Fixture;
	// A gap of 1.2 m.
	Fixture.MakeStaticBox("Beam", glm::vec3(3.0f, 2.2f, 0.0f), glm::vec3(1.0f, 1.0f, 5.0f));
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(1.5);
	CHECK(Fixture.GetFeet(Player).x < 2.0f);

	// Half as tall, with the feet where they were.
	Fixture.Collider(Player).HalfExtents.y = 0.15f;
	Fixture.Collider(Player).Offset.y = -0.45f;
	for (int32 Index = 0; Index < 90; ++Index)
	{
		Fixture.Step();
		REQUIRE(Fixture.Character(Player).bOnGround);
		// It is still the same body to everybody else.
		CHECK_FALSE(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Player, Fixture.Floor));
	}
	CHECK(Fixture.GetFeet(Player).x > 5.0f);
	CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
	FRaycastHit Hit;
	const glm::vec3 Head = Fixture.GetFeet(Player) + glm::vec3(0.0f, 1.0f, -5.0f);
	CHECK_FALSE(Fixture.World->Raycast(Head, glm::vec3(0.0f, 0.0f, 1.0f), 10.0f, Hit));

	Fixture.Collider(Player).HalfExtents.y = 0.6f;
	Fixture.Collider(Player).Offset.y = 0.0f;
	Fixture.Step();
	CHECK(Fixture.World->Raycast(Head, glm::vec3(0.0f, 0.0f, 1.0f), 10.0f, Hit));
	CHECK(Hit.Entity == Player);
}

TEST_CASE("The rest of the world notices characters")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Collider(Player).Layers = 2;
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(2.0f, 1.0f, 0.0f), glm::vec3(0.5f, 1.0f, 1.0f));
	Fixture.Collider(Zone).bIsTrigger = true;
	Fixture.Step();
	CHECK(Fixture.World->HasBody(Player));
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Fixture.Floor));

	const glm::vec3 Eye(0.0f, 1.0f, -5.0f);
	const glm::vec3 Ahead(0.0f, 0.0f, 1.0f);
	FRaycastHit Hit;
	CHECK(Fixture.World->Raycast(Eye, Ahead, 10.0f, Hit));
	CHECK(Hit.Entity == Player);
	CHECK(Hit.Distance == doctest::Approx(4.7f));
	CHECK_FALSE(Fixture.World->Raycast(Eye, Ahead, 10.0f, Hit, Player));
	CHECK_FALSE(Fixture.World->Raycast(Eye, Ahead, 10.0f, Hit, NullEntity, 1));
	CHECK(Fixture.World->OverlapSphere(glm::vec3(0.0f, 1.0f, 0.0f), 0.1f) == std::vector<FEntity>{Player});

	// One event for coming in and one for going out, and none for the floor it walks on.
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	std::vector<FCollisionEvent> Events;
	for (int32 Index = 0; Index < 90; ++Index)
	{
		Fixture.Step();
		const std::vector<FCollisionEvent>& New = Fixture.World->GetCollisionEvents();
		Events.insert(Events.end(), New.begin(), New.end());
	}
	REQUIRE(Events.size() == 2);
	CHECK(HasEvent({Events[0]}, ECollisionEventType::Begin, Player, Zone));
	CHECK(HasEvent({Events[1]}, ECollisionEventType::End, Player, Zone));
	CHECK((Events[0].bTrigger && Events[1].bTrigger));

	// What it touches ends with it.
	Fixture.Scene.DestroyEntity(Player);
	Fixture.Step();
	REQUIRE(Fixture.World->GetCollisionEvents().size() == 1);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Player, Fixture.Floor));
	CHECK_FALSE(Fixture.World->HasBody(Player));
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().empty());
}

TEST_CASE("A character passes through what its layers do not collide with")
{
	FCharacterFixture Fixture;
	const FEntity Wall = Fixture.MakeStaticBox("Wall", glm::vec3(2.0f, 1.0f, 0.0f), glm::vec3(0.5f, 1.0f, 5.0f));
	Fixture.Collider(Wall).Layers = 4;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.GetFeet(Player).x < 1.2f);
	Fixture.Collider(Player).CollidesWith = ~4u;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.GetFeet(Player).x > 3.0f);
	CHECK(Fixture.Character(Player).bOnGround);

	// A trigger passes through everything.
	Fixture.Collider(Player).bIsTrigger = true;
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.GetFeet(Player).y < -1.0f);
}

TEST_CASE("Characters stop each other, and carry each other")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	const FEntity Other = Fixture.MakeCharacter(glm::vec3(2.0f, 0.0f, 0.0f), "Other");

	SUBCASE("Neither pushes the other")
	{
		Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
		Fixture.Character(Other).Move = glm::vec3(-3.0f, 0.0f, 0.0f);
		bool bTouched = false;
		for (int32 Index = 0; Index < 60; ++Index)
		{
			Fixture.Step();
			bTouched =
				bTouched || HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::Begin, Player, Other);
		}
		CHECK(bTouched);
		CHECK(Fixture.GetFeet(Player).x == doctest::Approx(0.7f).epsilon(0.05));
		CHECK(Fixture.GetFeet(Other).x == doctest::Approx(1.3f).epsilon(0.05));
		Fixture.Character(Other).Move = glm::vec3(0.0f);
		Fixture.StepSeconds(1.0);
		CHECK(Fixture.GetFeet(Other).x == doctest::Approx(1.3f).epsilon(0.05));
	}
	SUBCASE("One on the other's head")
	{
		Fixture.Transform(Player).Position = glm::vec3(2.0f, 1.8f + FeetOffset + 0.02f, 0.0f);
		Fixture.Step(30);
		REQUIRE(Fixture.Character(Player).Ground == Other);
		Fixture.Character(Other).Move = glm::vec3(0.0f, 0.0f, 1.0f);
		Fixture.StepSeconds(2.0);
		CHECK(Fixture.Character(Player).Ground == Other);
		CHECK(IsNear(Fixture.GetFeet(Player) - Fixture.GetFeet(Other), glm::vec3(0.0f, 1.82f, 0.0f), 0.05f));
	}
}

TEST_CASE("What lies on a character falls when it walks away")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Collider(Player).Shape = EColliderShape::Box;
	Fixture.Collider(Player).HalfExtents = glm::vec3(0.5f, 0.9f, 0.5f);
	const FEntity Crate = Fixture.MakeBox(glm::vec3(0.0f, 2.5f, 0.0f), "Crate");
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Crate).Position.y == doctest::Approx(2.3f).epsilon(0.02));
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f), 0.002f));
	Fixture.Character(Player).Move = glm::vec3(5.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Transform(Crate).Position.y < 1.0f);

	// Also when it vanishes.
	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.Transform(Crate).Position = Fixture.Transform(Player).Position + glm::vec3(0.0f, 1.45f, 0.0f);
	Fixture.Transform(Crate).Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
	Fixture.StepSeconds(3.0);
	REQUIRE(Fixture.Transform(Crate).Position.y > 2.0f);
	Fixture.Transform(Player).Position = glm::vec3(-10.0f, FeetOffset, 0.0f);
	Fixture.StepSeconds(1.0);
	CHECK(Fixture.Transform(Crate).Position.y < 1.0f);
}

TEST_CASE("Joints hold bodies to a character")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	const FEntity Ball = Fixture.MakeBox(glm::vec3(0.0f, 0.5f, 1.5f), "Ball");
	Fixture.Collider(Ball).Shape = EColliderShape::Sphere;
	FJointComponent& Rope = Fixture.Scene.GetRegistry().AddComponent<FJointComponent>(Ball);
	Rope.Type = EJointType::Distance;
	Rope.Connected = Player;
	Rope.bLimits = true;
	Rope.LimitMax = 2.0f;
	Fixture.Character(Player).Move = glm::vec3(0.0f, 0.0f, -2.0f);
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.GetFeet(Player).z < -5.8f);
	CHECK(glm::distance(Fixture.Transform(Ball).Position, Fixture.Transform(Player).Position) < 2.2f);
}

TEST_CASE("A character walks over a triangle mesh as over one surface")
{
	// A grid of 1 m squares whose corners are at the same height.
	FMeshGeometry Grid;
	for (int32 Z = 0; Z <= 10; ++Z)
	{
		for (int32 X = 0; X <= 10; ++X)
		{
			Grid.Positions.push_back(glm::vec3(static_cast<float>(X) - 5.0f, 0.0f, static_cast<float>(Z) - 5.0f));
		}
	}
	for (uint32 Z = 0; Z < 10; ++Z)
	{
		for (uint32 X = 0; X < 10; ++X)
		{
			const uint32 Corner = Z * 11 + X;
			for (const uint32 Index : {Corner, Corner + 11, Corner + 1, Corner + 1, Corner + 11, Corner + 12})
			{
				Grid.Indices.push_back(Index);
			}
		}
	}
	FCharacterFixture Fixture(false, 0, [&Grid](uint32) { return &Grid; });
	const FEntity Ground = Fixture.MakeStaticBox("Ground", glm::vec3(0.0f), glm::vec3(1.0f));
	Fixture.Collider(Ground).Shape = EColliderShape::Mesh;
	Fixture.Collider(Ground).MeshId = 0;
	const FEntity Player = Fixture.MakeCharacter(glm::vec3(-4.0f, 0.0f, -3.3f));
	Fixture.Step();
	CHECK(Fixture.World->GetCollisionEvents().size() == 1);
	Fixture.Character(Player).Move = glm::vec3(4.0f, 0.0f, 3.1f);
	for (int32 Index = 0; Index < 110; ++Index)
	{
		Fixture.Step();
		REQUIRE(Fixture.World->GetCollisionEvents().empty());
		REQUIRE(Fixture.Character(Player).bOnGround);
		REQUIRE(std::abs(Fixture.GetFeet(Player).y) < 0.002f);
	}
	CHECK(Fixture.GetFeet(Player).x > 3.0f);

	// Like rigid bodies it comes through the surface from below.
	Fixture.Character(Player).Move = glm::vec3(0.0f);
	Fixture.Transform(Player).Position = glm::vec3(0.5f, -3.0f, 0.4f);
	Fixture.Character(Player).Velocity = glm::vec3(0.0f, 12.0f, 0.0f);
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.Character(Player).Ground == Ground);
}

TEST_CASE("A Character takes the place of a RigidBody")
{
	FWarningCapture Warnings;
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	FRigidBodyComponent& Body = Fixture.Scene.GetRegistry().AddComponent<FRigidBodyComponent>(Player);
	Body.LinearVelocity = glm::vec3(0.0f, 0.0f, 9.0f);
	Fixture.Step(30);
	CHECK(Warnings.TakeOnly("'Player' has a Character, so its RigidBody does nothing"));
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f), 0.002f));

	// Each takes over from the other.
	Fixture.Scene.GetRegistry().RemoveComponent<FCharacterComponent>(Player);
	Fixture.Step(30);
	CHECK(Fixture.GetFeet(Player).z > 2.0f);
	Fixture.Scene.GetRegistry().RemoveComponent<FRigidBodyComponent>(Player);
	const glm::vec3 Feet = Fixture.GetFeet(Player);
	Fixture.Step(30);
	CHECK(Fixture.World->HasBody(Player));
	CHECK(Fixture.GetFeet(Player) == Feet);
	Fixture.Scene.GetRegistry().AddComponent<FCharacterComponent>(Player);
	Fixture.Step();
	CHECK(Fixture.World->HasBody(Player));
	Fixture.Scene.GetRegistry().RemoveComponent<FColliderComponent>(Player);
	Fixture.Step();
	CHECK_FALSE(Fixture.World->HasBody(Player));
	CHECK(Warnings.Messages.empty());
}

TEST_CASE("Characters without a usable shape, or without room in the world, say so")
{
	FWarningCapture Warnings;
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	Fixture.Step(3);
	Fixture.Collider(Player).Shape = EColliderShape::ConvexHull;
	Fixture.Step(3);
	CHECK(Warnings.TakeOnly("'Player' has no physics body"));
	CHECK_FALSE(Fixture.World->HasBody(Player));
	Fixture.Collider(Player).Shape = EColliderShape::Capsule;
	Fixture.Step(3);
	CHECK(Fixture.World->HasBody(Player));
	CHECK(Warnings.Messages.empty());

	// The floor takes the only body there is.
	FPhysicsWorldDesc Desc;
	Desc.MaxBodies = 1;
	const std::unique_ptr<FPhysicsWorld> Small = FPhysicsWorld::Create(Desc);
	REQUIRE(Small != nullptr);
	const FColliderComponent Collider = Fixture.Collider(Player);
	Fixture.Scene.GetRegistry().RemoveComponent<FColliderComponent>(Player);
	Small->Step(Fixture.Scene, FixedStep);
	Fixture.Scene.GetRegistry().AddComponent<FColliderComponent>(Player) = Collider;
	Small->Step(Fixture.Scene, FixedStep);
	CHECK(Warnings.TakeOnly("Out of physics bodies"));
	CHECK_FALSE(Small->HasBody(Player));
}

TEST_CASE("Characters with odd settings still behave")
{
	FCharacterFixture Fixture;
	const FEntity Player = Fixture.MakeCharacter();
	FCharacterComponent& Character = Fixture.Character(Player);
	Character.Mass = 0.0f;
	Character.PushForce = -5.0f;
	Character.StepHeight = -1.0f;
	Character.Acceleration = -10.0f;
	Character.MaxSlope = 0.0f;
	Fixture.StepSeconds(1.0);
	CHECK(IsNear(Fixture.GetFeet(Player), glm::vec3(0.0f), 0.002f));
	CHECK(Fixture.Character(Player).bOnGround);
	// A slope limit of 90 degrees and more does not turn walls into ground.
	Fixture.Character(Player).MaxSlope = 120.0f;
	Fixture.Character(Player).Acceleration = 50.0f;
	Fixture.Character(Player).Move = glm::vec3(3.0f, 0.0f, 0.0f);
	Fixture.MakeStaticBox("Wall", glm::vec3(2.0f, 2.0f, 0.0f), glm::vec3(0.5f, 2.0f, 5.0f));
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.GetFeet(Player).x < 1.2f);
	CHECK(Fixture.GetFeet(Player).y == doctest::Approx(0.0f));
}
