#include "PhysicsFixture.h"

#include "Core/Particles.h"

// Particles that collide with real colliders. TestParticles.cpp has what they do then.

namespace
{
FEntity AddBall(FPhysicsFixture& Fixture, const glm::vec3& Position)
{
	const FEntity Entity = Fixture.Scene.CreateEntity("Ball");
	Fixture.Transform(Entity).Position = Position;
	FParticleSystemComponent& System = Fixture.Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Entity);
	System.bLoop = false;
	System.SpawnRate = 0.0f;
	System.BurstCount = 1;
	System.ShapeRadius = 0.0f;
	System.Speed = glm::vec2(0.0f);
	System.Size = glm::vec2(0.2f);
	System.Lifetime = glm::vec2(60.0f);
	System.Acceleration = glm::vec3(0.0f, -10.0f, 0.0f);
	System.Collision = EParticleCollision::Bounce;
	return Entity;
}

/** How high the ball of a system is. */
float GetHeight(FPhysicsFixture& Fixture, FEntity Entity)
{
	const FParticleSystemComponent& System = Fixture.Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Entity);
	REQUIRE(System.Particles.size() == 1);
	return System.Particles[0].Position.y;
}

void Play(FPhysicsFixture& Fixture, float Seconds)
{
	for (float Time = 0.0f; Time < Seconds; Time += 1.0f / 60.0f)
	{
		UpdateParticles(Fixture.Scene, 1.0f / 60.0f, Fixture.World.get());
	}
}
} // namespace

TEST_CASE("Particles come to rest on a scene that physics follows without playing it")
{
	FPhysicsFixture Fixture;
	const FEntity Crate = Fixture.MakeBox(glm::vec3(3.0f, 5.0f, 0.0f), "Crate");
	const FEntity OnFloor = AddBall(Fixture, glm::vec3(0.0f, 1.0f, 0.0f));
	const FEntity OnCrate = AddBall(Fixture, glm::vec3(3.0f, 7.0f, 0.0f));
	Fixture.World->Follow(Fixture.Scene);
	Play(Fixture, 5.0f);
	CHECK(GetHeight(Fixture, OnFloor) == doctest::Approx(0.1f).epsilon(0.02));
	CHECK(GetHeight(Fixture, OnCrate) == doctest::Approx(5.6f).epsilon(0.01));
	// Nothing fell, and no step was made.
	CHECK(Fixture.Transform(Crate).Position == glm::vec3(3.0f, 5.0f, 0.0f));
	CHECK(Fixture.Body(Crate).LinearVelocity == glm::vec3(0.0f));
	CHECK(Fixture.World->GetStepCount() == 0);

	// The crate is moved, turned into a platform, and taken away: what lay on it falls each time.
	Fixture.Transform(Crate).Position.y = 3.0f;
	Fixture.World->Follow(Fixture.Scene);
	Play(Fixture, 5.0f);
	CHECK(GetHeight(Fixture, OnCrate) == doctest::Approx(3.6f).epsilon(0.01));
	Fixture.Body(Crate).Type = EBodyType::Kinematic;
	Fixture.World->Follow(Fixture.Scene);
	Fixture.Transform(Crate).Position.y = 2.0f;
	Fixture.World->Follow(Fixture.Scene);
	Play(Fixture, 5.0f);
	CHECK(GetHeight(Fixture, OnCrate) == doctest::Approx(2.6f).epsilon(0.01));
	Fixture.Scene.DestroyEntity(Crate);
	Fixture.World->Follow(Fixture.Scene);
	Play(Fixture, 5.0f);
	CHECK(GetHeight(Fixture, OnCrate) == doctest::Approx(0.1f).epsilon(0.02));
}

TEST_CASE("Particles leave a collider that they begin in, and go through triggers")
{
	FPhysicsFixture Fixture;
	const FEntity Gun = Fixture.MakeStaticBox("Gun", glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.5f));
	const FEntity Zone = Fixture.MakeStaticBox("Zone", glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.5f));
	Fixture.Collider(Zone).bIsTrigger = true;
	const FEntity Ball = AddBall(Fixture, glm::vec3(0.0f, 5.0f, 0.0f));
	REQUIRE(Fixture.Transform(Gun).Position.y == 5.0f);
	Fixture.World->Follow(Fixture.Scene);
	Play(Fixture, 5.0f);
	CHECK(GetHeight(Fixture, Ball) == doctest::Approx(0.1f).epsilon(0.02));
}
