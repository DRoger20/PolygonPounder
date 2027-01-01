#include "Core/EngineTypes.h"
#include "Core/ParticleImages.h"
#include "Core/Particles.h"
#include "Core/PhysicsTypes.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/Trails.h"

#include <doctest/doctest.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <vector>

namespace
{
const glm::mat4 Origin(1.0f);

void UpdateTimes(FParticleSystemComponent& System, const glm::mat4& World, float DeltaSeconds, int32 NumFrames)
{
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		UpdateParticles(System, World, DeltaSeconds);
	}
}

/** All of them, the youngest first. */
std::vector<FParticle> GetByAge(const FParticleSystemComponent& System)
{
	std::vector<FParticle> Particles = System.Particles;
	std::sort(Particles.begin(), Particles.end(), [](const FParticle& A, const FParticle& B) { return A.Age < B.Age; });
	return Particles;
}

/** Particles that stand still where they begin and live long, all of the same size. */
FParticleSystemComponent MakeStill()
{
	FParticleSystemComponent System;
	System.Lifetime = glm::vec2(100.0f);
	System.Speed = glm::vec2(0.0f);
	System.Size = glm::vec2(0.5f);
	System.ShapeRadius = 0.0f;
	System.SpawnRate = 0.0f;
	return System;
}

FParticleSystemComponent MakeBurst(int32 Count)
{
	FParticleSystemComponent System = MakeStill();
	System.BurstCount = Count;
	System.bLoop = false;
	return System;
}

bool IsNear(const glm::vec3& A, const glm::vec3& B, float Tolerance = 1e-3f)
{
	return glm::distance(A, B) <= Tolerance;
}
} // namespace

TEST_CASE("Particles are made at the rate that is asked for, whatever the frames")
{
	FParticleSystemComponent System = MakeStill();
	System.SpawnRate = 50.5f;
	SUBCASE("60 frames per second")
	{
		UpdateTimes(System, Origin, 1.0f / 60.0f, 120);
	}
	SUBCASE("10 frames per second")
	{
		UpdateTimes(System, Origin, 0.1f, 20);
	}
	SUBCASE("One long frame")
	{
		UpdateTimes(System, Origin, 2.0f, 1);
	}
	CHECK(System.Particles.size() == 101);
	CHECK(System.NumParticles == 101);
	// Evenly over the time, not all of them at the beginning of a frame.
	const std::vector<FParticle> Particles = GetByAge(System);
	for (size_t Index = 1; Index < Particles.size(); ++Index)
	{
		CHECK(Particles[Index].Age - Particles[Index - 1].Age == doctest::Approx(1.0 / 50.5).epsilon(0.02));
	}
	CHECK_FALSE(System.bFinished);
}

TEST_CASE("An effect looks the same however long the frames are")
{
	FParticleSystemComponent System;
	System.SpawnRate = 37.3f;
	System.BurstCount = 11;
	System.Duration = 0.77f;
	System.Lifetime = glm::vec2(0.3f, 1.3f);
	System.ConeAngle = 40.0f;
	System.Speed = glm::vec2(2.0f, 5.0f);
	System.Acceleration = glm::vec3(1.0f, -9.81f, 0.0f);
	System.RotationRate = glm::vec2(-90.0f, 90.0f);
	SUBCASE("Without drag") {}
	SUBCASE("With a little drag")
	{
		System.Drag = 0.05f;
	}
	SUBCASE("With much drag")
	{
		System.Drag = 4.0f;
	}
	const glm::mat4 World = glm::rotate(glm::translate(Origin, glm::vec3(5.0f, 1.0f, 2.0f)), 0.7f, glm::vec3(0, 0, 1));

	FParticleSystemComponent Fine = System;
	UpdateTimes(Fine, World, 1.0f / 120.0f, 240);
	// Those of a burst are as old as each other, but no two live equally long.
	const auto GetByLifetime = [](const FParticleSystemComponent& From)
	{
		std::vector<FParticle> Particles = From.Particles;
		std::sort(Particles.begin(),
				  Particles.end(),
				  [](const FParticle& A, const FParticle& B) { return A.Lifetime < B.Lifetime; });
		return Particles;
	};
	const std::vector<FParticle> Expected = GetByLifetime(Fine);
	REQUIRE(Expected.size() > 20);
	// Down to frames that are longer than the shortest life and nearly as long as a run.
	for (const int32 NumFrames : {60, 13, 3})
	{
		CAPTURE(NumFrames);
		FParticleSystemComponent Coarse = System;
		UpdateTimes(Coarse, World, 2.0f / static_cast<float>(NumFrames), NumFrames);
		const std::vector<FParticle> Particles = GetByLifetime(Coarse);
		REQUIRE(Particles.size() == Expected.size());
		for (size_t Index = 0; Index < Particles.size(); ++Index)
		{
			CHECK(IsNear(Particles[Index].Position, Expected[Index].Position, 5e-3f));
			CHECK(IsNear(Particles[Index].Velocity, Expected[Index].Velocity, 5e-3f));
			CHECK(Particles[Index].Rotation == doctest::Approx(Expected[Index].Rotation).epsilon(0.001));
		}
	}
}

TEST_CASE("Particles fall, are slowed down by drag, and end with their lifetime")
{
	FParticleSystemComponent System = MakeBurst(1);
	System.Speed = glm::vec2(4.0f);
	System.ConeAngle = 0.0f;
	System.Lifetime = glm::vec2(2.0f);
	SUBCASE("They fall as anything does")
	{
		System.Acceleration = glm::vec3(0.0f, -10.0f, 0.0f);
		UpdateTimes(System, Origin, 0.1f, 10);
		REQUIRE(System.Particles.size() == 1);
		CHECK(IsNear(System.Particles[0].Position, glm::vec3(0.0f, 4.0f - 5.0f, 0.0f)));
		CHECK(IsNear(System.Particles[0].Velocity, glm::vec3(0.0f, 4.0f - 10.0f, 0.0f)));
	}
	SUBCASE("Drag leaves 37% after 1 / Drag seconds")
	{
		System.Drag = 2.0f;
		UpdateTimes(System, Origin, 0.05f, 10);
		REQUIRE(System.Particles.size() == 1);
		CHECK(System.Particles[0].Velocity.y == doctest::Approx(4.0 * std::exp(-1.0)));
		CHECK(System.Particles[0].Position.y == doctest::Approx(4.0 * (1.0 - std::exp(-1.0)) / 2.0));
	}
	UpdateTimes(System, Origin, 0.1f, 9);
	CHECK(System.Particles.size() == 1);
	CHECK_FALSE(System.bFinished);
	UpdateTimes(System, Origin, 0.1f, 7);
	CHECK(System.Particles.empty());
	CHECK(System.NumParticles == 0);
	CHECK(System.bFinished);
}

TEST_CASE("Bursts come at the beginning, and again after each Duration with Loop")
{
	FParticleSystemComponent System = MakeBurst(5);
	System.Duration = 0.5f;
	UpdateParticles(System, Origin, 0.01f);
	CHECK(System.Particles.size() == 5);

	SUBCASE("Once without Loop")
	{
		UpdateTimes(System, Origin, 0.01f, 300);
		CHECK(System.Particles.size() == 5);
		CHECK(System.Time == 0.5f);
		CHECK_FALSE(System.bFinished);
	}
	SUBCASE("Over and over with it")
	{
		System.bLoop = true;
		UpdateTimes(System, Origin, 0.01f, 48);
		CHECK(System.Particles.size() == 5);
		UpdateTimes(System, Origin, 0.01f, 3);
		CHECK(System.Particles.size() == 10);
		// Several in one long frame, each at its own time.
		UpdateParticles(System, Origin, 1.6f);
		CHECK(System.Particles.size() == 25);
		const std::vector<FParticle> Particles = GetByAge(System);
		for (size_t Burst = 1; Burst < 5; ++Burst)
		{
			CHECK(Particles[Burst * 5].Age - Particles[Burst * 5 - 1].Age == doctest::Approx(0.5).epsilon(0.001));
		}
	}
	SUBCASE("Without Duration a burst is all there is")
	{
		System.Duration = 0.0f;
		UpdateTimes(System, Origin, 0.01f, 10);
		CHECK(System.Particles.size() == 5);
	}
}

TEST_CASE("A particle system is stopped, played on and played anew")
{
	FParticleSystemComponent System = MakeStill();
	System.SpawnRate = 10.0f;
	System.BurstCount = 3;
	System.Lifetime = glm::vec2(0.5f);
	System.Duration = 100.0f;
	UpdateTimes(System, Origin, 0.1f, 20);
	const size_t NumParticles = System.Particles.size();
	CHECK(NumParticles >= 4);

	System.Stop();
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.size() < NumParticles);
	CHECK_FALSE(System.Particles.empty());
	CHECK_FALSE(System.bFinished);
	UpdateTimes(System, Origin, 0.1f, 6);
	CHECK(System.Particles.empty());
	CHECK(System.bFinished);

	SUBCASE("Playing goes on where it was, without another burst")
	{
		System.bPlaying = true;
		UpdateParticles(System, Origin, 0.05f);
		CHECK_FALSE(System.bFinished);
		CHECK(System.Time == doctest::Approx(2.05));
		CHECK(System.Particles.size() <= 1);
	}
	SUBCASE("Play begins anew")
	{
		System.Play();
		CHECK_FALSE(System.bFinished);
		UpdateParticles(System, Origin, 0.05f);
		CHECK(System.Particles.size() == 3);
	}
	SUBCASE("Setting the time to 0 does too, also while it plays")
	{
		System.Play();
		UpdateParticles(System, Origin, 0.05f);
		System.Time = 0.0f;
		UpdateParticles(System, Origin, 0.01f);
		CHECK(System.Particles.size() == 6);
	}
}

TEST_CASE("A particle system that waits to be played is not finished")
{
	FParticleSystemComponent System = MakeBurst(4);
	System.bPlaying = false;
	UpdateTimes(System, Origin, 0.1f, 10);
	CHECK(System.Particles.empty());
	CHECK_FALSE(System.bFinished);
	System.Play();
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.size() == 4);
}

TEST_CASE("Warming up is having played before")
{
	FParticleSystemComponent System;
	System.SpawnRate = 41.7f;
	System.Lifetime = glm::vec2(2.0f);
	System.Duration = 0.7f;
	System.BurstCount = 2;
	FParticleSystemComponent Played = System;
	UpdateTimes(Played, Origin, 0.1f, 51);
	System.WarmupTime = 5.0f;
	UpdateParticles(System, Origin, 0.1f);
	const std::vector<FParticle> Expected = GetByAge(Played);
	const std::vector<FParticle> Particles = GetByAge(System);
	REQUIRE(Particles.size() == Expected.size());
	CHECK(System.Time == doctest::Approx(Played.Time).epsilon(0.001));

	// Only once: the next frame is as long as it is.
	UpdateParticles(System, Origin, 0.1f);
	UpdateParticles(Played, Origin, 0.1f);
	CHECK(System.Particles.size() == Played.Particles.size());

	// Hours take no time, since what has ended by now is not made.
	FParticleSystemComponent Long = System;
	Long.Duration = 0.0f;
	Long.WarmupTime = 1.0e7f;
	Long.Play();
	Long.Particles.clear();
	UpdateParticles(Long, Origin, 0.1f);
	CHECK(Long.Particles.size() > 60);
}

TEST_CASE("There are never more particles than MaxParticles")
{
	FParticleSystemComponent System = MakeStill();
	System.SpawnRate = 1000.0f;
	System.BurstCount = 100;
	System.MaxParticles = 20;
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.size() == 20);
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.size() == 20);
	System.MaxParticles = 5;
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.size() == 5);
	System.MaxParticles = -1;
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.Particles.empty());

	System.MaxParticles = std::numeric_limits<int32>::max();
	System.SpawnRate = std::numeric_limits<float>::infinity();
	UpdateParticles(System, Origin, 1.0f);
	CHECK(System.Particles.size() == static_cast<size_t>(MaxParticlesPerSystem));
}

TEST_CASE("Particles begin in their shape and go the way it says")
{
	FParticleSystemComponent System = MakeBurst(1000);
	System.Speed = glm::vec2(1.0f, 3.0f);
	System.ShapeRadius = 2.0f;
	System.ShapeSize = glm::vec3(2.0f, 4.0f, 6.0f);
	// So short that they have hardly moved.
	constexpr float Moment = 1e-5f;

	SUBCASE("Cone")
	{
		System.ConeAngle = 30.0f;
		UpdateParticles(System, Origin, Moment);
		REQUIRE(System.Particles.size() == 1000);
		int32 NumOuter = 0;
		float SmallestY = 1.0f;
		for (const FParticle& Particle : System.Particles)
		{
			const float Radius = glm::length(glm::vec2(Particle.Position.x, Particle.Position.z));
			const float Speed = glm::length(Particle.Velocity);
			CHECK(std::abs(Particle.Position.y) < 1e-3f);
			CHECK(Radius <= 2.001f);
			CHECK((Speed >= 0.999f && Speed <= 3.001f));
			SmallestY = std::min(SmallestY, Particle.Velocity.y / Speed);
			NumOuter += Radius > std::sqrt(2.0f) ? 1 : 0;
		}
		CHECK(SmallestY >= std::cos(glm::radians(30.1f)));
		CHECK(SmallestY < std::cos(glm::radians(28.0f)));
		// Half of a disc is beyond 71% of its radius.
		CHECK((NumOuter > 430 && NumOuter < 570));
	}
	SUBCASE("A cone of 180 degrees is all around")
	{
		System.ConeAngle = 180.0f;
		UpdateParticles(System, Origin, Moment);
		const auto GoesDown = [](const FParticle& Particle) { return Particle.Velocity.y < 0.0f; };
		const auto NumDown = std::count_if(System.Particles.begin(), System.Particles.end(), GoesDown);
		CHECK((NumDown > 430 && NumDown < 570));
	}
	SUBCASE("Sphere")
	{
		System.Shape = EParticleShape::Sphere;
		UpdateParticles(System, Origin, Moment);
		glm::vec3 Middle(0.0f);
		for (const FParticle& Particle : System.Particles)
		{
			CHECK(glm::length(Particle.Position) <= 2.001f);
			CHECK(glm::dot(Particle.Position, Particle.Velocity) >= 0.0f);
			Middle += Particle.Position / 1000.0f;
		}
		CHECK(glm::length(Middle) < 0.2f);
	}
	SUBCASE("Box")
	{
		System.Shape = EParticleShape::Box;
		UpdateParticles(System, Origin, Moment);
		glm::vec3 Farthest(0.0f);
		for (const FParticle& Particle : System.Particles)
		{
			Farthest = glm::max(Farthest, glm::abs(Particle.Position));
			CHECK(Particle.Velocity.x == 0.0f);
			CHECK(Particle.Velocity.y >= 1.0f);
		}
		CHECK(IsNear(Farthest, glm::vec3(1.0f, 2.0f, 3.0f), 0.05f));
	}
	SUBCASE("The entity turns, moves and scales it")
	{
		System.Shape = EParticleShape::Box;
		System.Speed = glm::vec2(1.0f);
		// +Y becomes +X, twice as large.
		const glm::mat4 World = glm::scale(glm::rotate(glm::translate(Origin, glm::vec3(10.0f, 0.0f, 0.0f)),
													   -glm::half_pi<float>(),
													   glm::vec3(0, 0, 1)),
										   glm::vec3(2.0f));
		UpdateParticles(System, World, Moment);
		for (const FParticle& Particle : System.Particles)
		{
			CHECK((Particle.Position.x >= 5.999f && Particle.Position.x <= 14.001f));
			CHECK(IsNear(Particle.Velocity, glm::vec3(2.0f, 0.0f, 0.0f)));
			CHECK(Particle.Size == doctest::Approx(1.0f));
		}
	}
}

TEST_CASE("Particles stay in the world behind a moving entity, or move with it")
{
	FParticleSystemComponent System = MakeStill();
	System.SpawnRate = 100.0f;
	const auto At = [](float X) { return glm::translate(Origin, glm::vec3(X, 0.0f, 0.0f)); };

	SUBCASE("A trail without gaps")
	{
		// 20 metres per second, at 10 frames per second.
		for (int32 Frame = 0; Frame <= 10; ++Frame)
		{
			UpdateParticles(System, At(2.0f * static_cast<float>(Frame)), 0.1f);
		}
		const std::vector<FParticle> Particles = GetByAge(System);
		REQUIRE(Particles.size() == 110);
		CHECK(Particles.front().Position.x == doctest::Approx(20.0f).epsilon(0.01));
		for (size_t Index = 1; Index < 100; ++Index)
		{
			CHECK(Particles[Index - 1].Position.x - Particles[Index].Position.x == doctest::Approx(0.2f).epsilon(0.02));
		}
	}
	SUBCASE("Played anew elsewhere, there are none on the way there")
	{
		UpdateParticles(System, At(0.0f), 0.1f);
		System.Particles.clear();
		System.Play();
		UpdateParticles(System, At(50.0f), 0.1f);
		REQUIRE_FALSE(System.Particles.empty());
		for (const FParticle& Particle : System.Particles)
		{
			CHECK(Particle.Position.x == 50.0f);
		}
	}
	SUBCASE("In the entity's space all move with it, and are as large as it")
	{
		System.bLocalSpace = true;
		System.ShapeRadius = 1.0f;
		UpdateParticles(System, At(0.0f), 0.5f);
		const glm::mat4 World = glm::scale(At(30.0f), glm::vec3(3.0f));
		UpdateParticles(System, World, 0.5f);
		REQUIRE(System.Particles.size() == 100);
		for (const FParticle& Particle : System.Particles)
		{
			const FParticleSprite Sprite = MakeParticleSprite(System, Particle, World);
			CHECK((Sprite.Position.x >= 27.0f && Sprite.Position.x <= 33.0f));
			CHECK(Sprite.Size == doctest::Approx(1.5f));
		}
		// The numbers of the one space mean nothing in the other.
		System.bLocalSpace = false;
		UpdateParticles(System, World, 0.1f);
		CHECK(System.Particles.size() == 10);
	}
	SUBCASE("In the entity's space they still fall down in the world")
	{
		System.bLocalSpace = true;
		System.Acceleration = glm::vec3(0.0f, -10.0f, 0.0f);
		System.BurstCount = 1;
		System.SpawnRate = 0.0f;
		const glm::mat4 World =
			glm::scale(glm::rotate(Origin, 1.0f, glm::normalize(glm::vec3(1, 2, 3))), glm::vec3(2.0f));
		UpdateTimes(System, World, 0.1f, 10);
		REQUIRE(System.Particles.size() == 1);
		CHECK(IsNear(MakeParticleSprite(System, System.Particles[0], World).Position, glm::vec3(0.0f, -5.0f, 0.0f)));
	}
}

TEST_CASE("A particle's look changes over its life")
{
	FParticleSystemComponent System;
	System.EndScale = 3.0f;
	System.StartColor = glm::vec4(1.0f, 0.5f, 0.0f, 0.8f);
	System.EndColor = glm::vec4(0.0f, 0.5f, 1.0f, 0.0f);
	System.FadeIn = 0.5f;
	System.Intensity = 4.0f;
	System.Stretch = 0.1f;
	FParticle Particle;
	Particle.Position = glm::vec3(1.0f, 2.0f, 3.0f);
	Particle.Velocity = glm::vec3(0.0f, 5.0f, 0.0f);
	Particle.Lifetime = 2.0f;
	Particle.Size = 0.5f;
	Particle.Rotation = 1.0f;

	FParticleSprite Sprite = MakeParticleSprite(System, Particle, Origin);
	CHECK(Sprite.Position == Particle.Position);
	CHECK(Sprite.Size == doctest::Approx(0.5f));
	CHECK(IsNear(Sprite.Color, glm::vec3(4.0f, 2.0f, 0.0f)));
	CHECK(Sprite.Color.a == 0.0f);
	CHECK(IsNear(Sprite.Stretch, glm::vec3(0.0f, 0.5f, 0.0f)));
	CHECK(Sprite.Rotation == 1.0f);

	Particle.Age = 0.5f;
	Sprite = MakeParticleSprite(System, Particle, Origin);
	CHECK(Sprite.Size == doctest::Approx(0.75f));
	CHECK(IsNear(Sprite.Color, glm::vec3(3.0f, 2.0f, 1.0f)));
	CHECK(Sprite.Color.a == doctest::Approx(0.6f * 0.5f));

	Particle.Age = 1.5f;
	Sprite = MakeParticleSprite(System, Particle, Origin);
	CHECK(Sprite.Color.a == doctest::Approx(0.2f));

	// Shrinking beyond nothing is nothing.
	System.EndScale = -1.0f;
	CHECK(MakeParticleSprite(System, Particle, Origin).Size == 0.0f);
}

TEST_CASE("Particles show the images in their texture")
{
	FParticleSystemComponent System;
	FParticle Particle;
	Particle.Lifetime = 1.0f;
	Particle.Image = 0.99999f;
	CHECK(GetParticleImageGrid(System) == glm::ivec2(1));
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 0);

	System.ImageColumns = 4;
	System.ImageRows = 2;
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 7);
	Particle.Image = 0.3f;
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 2);

	System.Images = EParticleImages::OverLife;
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 0);
	Particle.Age = 0.5f;
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 4);
	Particle.Age = 1.0f;
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 7);

	System.ImageColumns = -3;
	System.ImageRows = 0;
	CHECK(GetParticleImageGrid(System) == glm::ivec2(1));
	CHECK(MakeParticleSprite(System, Particle, Origin).Image == 0);

	// Of several, each picks one by itself.
	FParticleSystemComponent Burst = MakeBurst(400);
	Burst.ImageColumns = 2;
	Burst.ImageRows = 2;
	UpdateParticles(Burst, Origin, 0.1f);
	std::vector<int32> Counts(4);
	for (const FParticle& One : Burst.Particles)
	{
		++Counts.at(static_cast<size_t>(MakeParticleSprite(Burst, One, Origin).Image));
	}
	CHECK(*std::min_element(Counts.begin(), Counts.end()) > 60);
}

TEST_CASE("The bounds of particles have room for how they are drawn")
{
	FParticleSystemComponent System = MakeStill();
	CHECK(GetParticleBounds(System, Origin).GetExtent() == glm::vec3(0.0f));

	FParticle Particle;
	Particle.Position = glm::vec3(10.0f, 0.0f, 0.0f);
	Particle.Velocity = glm::vec3(0.0f, 0.0f, 20.0f);
	Particle.Size = 2.0f;
	System.Particles = {Particle};
	const FBounds One = GetParticleBounds(System, Origin);
	// The corner of a square that is turned by 45 degrees.
	CHECK(IsNear(One.Min, glm::vec3(10.0f - std::sqrt(2.0f), -std::sqrt(2.0f), -std::sqrt(2.0f))));
	CHECK(IsNear(One.Max, glm::vec3(10.0f + std::sqrt(2.0f), std::sqrt(2.0f), std::sqrt(2.0f))));

	System.Stretch = 0.5f;
	Particle.Position = glm::vec3(-10.0f, 0.0f, 0.0f);
	System.Particles.push_back(Particle);
	const FBounds Both = GetParticleBounds(System, Origin);
	CHECK(IsNear(Both.Min, glm::vec3(-10.0f - std::sqrt(2.0f), -std::sqrt(2.0f), -10.0f - std::sqrt(2.0f))));
	CHECK(IsNear(Both.Max, glm::vec3(10.0f + std::sqrt(2.0f), std::sqrt(2.0f), std::sqrt(2.0f))));
}

TEST_CASE("Values that make no sense do no harm")
{
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	FParticleSystemComponent System;
	System.BurstCount = 10;
	glm::mat4 World = Origin;
	SUBCASE("Negative numbers")
	{
		System.Duration = -1.0f;
		System.WarmupTime = -5.0f;
		System.SpawnRate = -10.0f;
		System.Drag = -3.0f;
		System.Lifetime = glm::vec2(-1.0f);
		System.BurstCount = -4;
		System.ConeAngle = -90.0f;
		UpdateTimes(System, World, 0.1f, 5);
		CHECK(System.Particles.empty());
	}
	SUBCASE("No numbers")
	{
		System.Duration = NaN;
		System.SpawnRate = NaN;
		System.Lifetime = glm::vec2(NaN);
		System.Time = NaN;
		System.WarmupTime = NaN;
		UpdateTimes(System, World, 0.1f, 5);
		CHECK(System.Particles.empty());
	}
	SUBCASE("A lifetime from more to less is the same range")
	{
		System.Lifetime = glm::vec2(2.0f, 1.0f);
		UpdateParticles(System, World, 0.1f);
		REQUIRE(System.Particles.size() >= 10);
		for (const FParticle& Particle : System.Particles)
		{
			CHECK((Particle.Lifetime >= 1.0f && Particle.Lifetime <= 2.0f));
		}
	}
	SUBCASE("An entity without size")
	{
		System.bLocalSpace = true;
		System.Acceleration = glm::vec3(0.0f, -10.0f, 0.0f);
		World = glm::scale(Origin, glm::vec3(1.0f, 0.0f, 1.0f));
		UpdateTimes(System, World, 0.1f, 5);
		for (const FParticle& Particle : System.Particles)
		{
			CHECK(std::isfinite(Particle.Position.y));
		}
	}
	SUBCASE("No time, or time that goes back")
	{
		UpdateParticles(System, World, 0.0f);
		UpdateParticles(System, World, -1.0f);
		UpdateParticles(System, World, NaN);
		CHECK(System.Particles.empty());
		CHECK(System.Time == 0.0f);
	}
}

TEST_CASE("Particle systems of a scene differ from each other, and are the same in each run")
{
	const auto Play = [](FScene& Scene)
	{
		for (const char* Name : {"First", "Second"})
		{
			Scene.GetRegistry()
				.AddComponent<FParticleSystemComponent>(Scene.CreateEntity(Name), MakeBurst(1))
				.Rotation = glm::vec2(0.0f, 360.0f);
		}
		UpdateParticles(Scene, 0.1f);
		const auto GetRotation = [&Scene](const char* Name)
		{
			return Scene.GetRegistry()
				.GetComponent<FParticleSystemComponent>(Scene.FindEntityByName(Name))
				.Particles.at(0)
				.Rotation;
		};
		return glm::vec2(GetRotation("First"), GetRotation("Second"));
	};
	FScene One;
	FScene Other;
	const glm::vec2 Rotations = Play(One);
	CHECK(Rotations.x != Rotations.y);
	CHECK(Play(Other) == Rotations);

	// As when it was loaded.
	ResetParticles(One);
	const FParticleSystemComponent& First =
		One.GetRegistry().GetComponent<FParticleSystemComponent>(One.FindEntityByName("First"));
	CHECK(First.Particles.empty());
	CHECK(First.NumParticles == 0);
	CHECK(First.Time == 0.0f);
	UpdateParticles(One, 0.1f);
	CHECK(First.Particles.at(0).Rotation == Rotations.x);
}

TEST_CASE("Particles come from where their entity is in the world")
{
	FScene Scene;
	const FEntity Parent = Scene.CreateEntity("Parent");
	const FEntity Child = Scene.CreateEntity("Child");
	REQUIRE(Scene.SetParent(Child, Parent));
	Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position = glm::vec3(3.0f, 0.0f, 0.0f);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Child).Position = glm::vec3(0.0f, 2.0f, 0.0f);
	const FParticleSystemComponent& System =
		Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Child, MakeBurst(1));
	UpdateParticles(Scene, 0.1f);
	REQUIRE(System.Particles.size() == 1);
	CHECK(IsNear(System.Particles[0].Position, glm::vec3(3.0f, 2.0f, 0.0f)));
}

TEST_CASE("In a game, effects that are finished go with their entities")
{
	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Explosion = Scene.CreateEntity("Explosion");
	const FEntity Smoke = Scene.CreateEntity("Smoke");
	const FEntity Marker = Scene.CreateEntity("Marker");
	REQUIRE(Scene.SetParent(Smoke, Explosion));
	REQUIRE(Scene.SetParent(Marker, Explosion));
	const auto AddSystem = [&](FEntity Entity, float Lifetime) -> FParticleSystemComponent&
	{
		FParticleSystemComponent& System = Registry.AddComponent<FParticleSystemComponent>(Entity, MakeBurst(3));
		System.Lifetime = glm::vec2(Lifetime);
		System.Duration = 0.1f;
		return System;
	};
	AddSystem(Explosion, 0.5f).bDestroyWhenFinished = true;
	AddSystem(Smoke, 1.5f);

	FParticleUpdateSystem System(Scene);
	const auto Play = [&](double Seconds)
	{
		for (int32 Frame = 0; Frame < static_cast<int32>(std::lround(Seconds * 20.0)); ++Frame)
		{
			System.OnUpdate(Scene, 0.05);
		}
	};
	SUBCASE("Once all below it are finished too")
	{
		Play(1.0);
		REQUIRE(Registry.IsValid(Explosion));
		CHECK(Registry.GetComponent<FParticleSystemComponent>(Explosion).bFinished);
		Play(1.0);
		CHECK_FALSE(Registry.IsValid(Explosion));
		CHECK_FALSE(Registry.IsValid(Smoke));
		CHECK_FALSE(Registry.IsValid(Marker));
	}
	SUBCASE("One below that nobody plays does not keep it")
	{
		Registry.GetComponent<FParticleSystemComponent>(Smoke).bPlaying = false;
		Play(1.0);
		CHECK_FALSE(Registry.IsValid(Explosion));
	}
	SUBCASE("One that goes on for ever does, until it is stopped")
	{
		Registry.GetComponent<FParticleSystemComponent>(Smoke).bLoop = true;
		Play(3.0);
		REQUIRE(Registry.IsValid(Explosion));
		Registry.GetComponent<FParticleSystemComponent>(Smoke).Stop();
		Play(2.0);
		CHECK_FALSE(Registry.IsValid(Explosion));
	}
	SUBCASE("Both ask for it")
	{
		Registry.GetComponent<FParticleSystemComponent>(Smoke).bDestroyWhenFinished = true;
		Registry.GetComponent<FParticleSystemComponent>(Smoke).Lifetime = glm::vec2(0.5f);
		Play(1.0);
		CHECK_FALSE(Registry.IsValid(Explosion));
	}
	SUBCASE("Not in the editor, which only shows them")
	{
		UpdateParticles(Scene, 5.0f);
		CHECK(Registry.IsValid(Explosion));
	}
	SUBCASE("A game begins with what its scene has, not with what was shown before")
	{
		UpdateParticles(Scene, 0.2f);
		REQUIRE_FALSE(Registry.GetComponent<FParticleSystemComponent>(Smoke).Particles.empty());
		const FParticleUpdateSystem Game(Scene);
		CHECK(Registry.GetComponent<FParticleSystemComponent>(Smoke).Particles.empty());
		CHECK(Registry.GetComponent<FParticleSystemComponent>(Smoke).Time == 0.0f);
	}
}

namespace
{
/** A floor at y = 0, which may slope up along X, and a wall at x = WallX that looks along -X. */
class FTestGround final : public IPhysicsWorld
{
public:
	bool Raycast(const glm::vec3& From,
				 const glm::vec3& Direction,
				 float MaxDistance,
				 FRaycastHit& OutHit,
				 FEntity,
				 uint32 Layers) const override
	{
		++NumRays;
		bool bFound = false;
		const glm::vec3 Unit = glm::normalize(Direction);
		const auto HitPlane = [&](const glm::vec3& Normal, const glm::vec3& Point)
		{
			const float Toward = glm::dot(Unit, Normal);
			const float Distance = Toward < 0.0f ? glm::dot(Point - From, Normal) / Toward : -1.0f;
			if (Distance >= 0.0f && Distance <= (bFound ? OutHit.Distance : MaxDistance))
			{
				bFound = true;
				OutHit.Distance = Distance;
				OutHit.Position = From + Unit * Distance;
				OutHit.Normal = Normal;
			}
		};
		if ((Layers & 1u) != 0)
		{
			HitPlane(glm::normalize(glm::vec3(-Slope, 1.0f, 0.0f)), glm::vec3(0.0f));
			HitPlane(glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(WallX, 0.0f, 0.0f));
		}
		return bFound;
	}

	void Follow(FScene&) override {}
	std::vector<FEntity> OverlapSphere(const glm::vec3&, float, uint32) const override { return {}; }
	bool AddForce(FEntity, const glm::vec3&) override { return false; }
	bool AddImpulse(FEntity, const glm::vec3&) override { return false; }
	bool AddTorque(FEntity, const glm::vec3&) override { return false; }
	bool AddAngularImpulse(FEntity, const glm::vec3&) override { return false; }
	void SetGravity(const glm::vec3&) override {}
	glm::vec3 GetGravity() const override { return glm::vec3(0.0f); }
	const std::vector<FCollisionEvent>& GetCollisionEvents() const override { return Events; }
	const std::vector<FJointBreakEvent>& GetJointBreakEvents() const override { return Breaks; }
	uint64 GetStepCount() const override { return 0; }

	/** Metres up for each along X. */
	float Slope = 0.0f;
	float WallX = 1000.0f;
	mutable int32 NumRays = 0;
	std::vector<FCollisionEvent> Events;
	std::vector<FJointBreakEvent> Breaks;
};

/** One ball of 0.2 m that begins at the origin, with what collides. */
FParticleSystemComponent MakeBall(const glm::vec3& Acceleration)
{
	FParticleSystemComponent System = MakeBurst(1);
	System.Size = glm::vec2(0.2f);
	System.Acceleration = Acceleration;
	System.Collision = EParticleCollision::Bounce;
	System.Bounce = 0.5f;
	System.Friction = 0.0f;
	return System;
}

const glm::vec3 Fall(0.0f, -10.0f, 0.0f);

glm::mat4 At(float X, float Y)
{
	return glm::translate(Origin, glm::vec3(X, Y, 0.0f));
}

/** Plays for some seconds. */
void Play(FParticleSystemComponent& System,
		  const glm::mat4& World,
		  const IPhysicsWorld& Ground,
		  float Seconds,
		  float Rate = 60.0f)
{
	const int32 NumFrames = static_cast<int32>(std::lround(Seconds * Rate));
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		UpdateParticles(System, World, 1.0f / Rate, &Ground);
	}
}
} // namespace

TEST_CASE("Particles bounce off the ground, as high as Bounce says, whatever the frame rate")
{
	const FTestGround Ground;
	float Rate = 60.0f;
	SUBCASE("60 frames per second") {}
	SUBCASE("200 frames per second")
	{
		Rate = 200.0f;
	}
	SUBCASE("10 frames per second")
	{
		Rate = 10.0f;
	}
	// 1.8 m down to where its edge touches: 0.6 s, at 6 m/s. Up again at 3 m/s for 0.3 s, by 0.45 m.
	FParticleSystemComponent System = MakeBall(Fall);
	Play(System, At(0.0f, 1.9f), Ground, 0.5f, Rate);
	REQUIRE(System.Particles.size() == 1);
	CHECK(System.Particles[0].Position.y == doctest::Approx(1.9f - 1.25f).epsilon(0.01));
	Play(System, At(0.0f, 1.9f), Ground, 0.4f, Rate);
	CHECK(System.Particles[0].Position.y == doctest::Approx(0.55f).epsilon(0.1));
	// At rest on the ground in the end, and never in it.
	Play(System, At(0.0f, 1.9f), Ground, 5.0f, Rate);
	CHECK(System.Particles[0].Position.y == doctest::Approx(0.1f).epsilon(0.01));
	CHECK(glm::length(System.Particles[0].Velocity) < 0.01f);
}

TEST_CASE("Particles slide along the ground until friction has stopped them")
{
	FTestGround Ground;
	FParticleSystemComponent System = MakeBall(Fall);
	const auto Push = [&](const glm::vec3& Velocity)
	{
		Play(System, At(0.0f, 0.1f), Ground, 0.1f);
		REQUIRE(System.Particles.size() == 1);
		System.Particles[0].Velocity = Velocity;
		System.Particles[0].RotationRate = 10.0f;
	};
	float Rate = 60.0f;
	SUBCASE("60 frames per second") {}
	SUBCASE("10 frames per second")
	{
		Rate = 10.0f;
	}
	SUBCASE("On ice")
	{
		Push(glm::vec3(2.0f, 0.0f, 0.0f));
		Play(System, At(0.0f, 0.1f), Ground, 2.0f, Rate);
		CHECK(IsNear(System.Particles[0].Position, glm::vec3(4.0f, 0.1f, 0.0f), 0.01f));
		return;
	}
	SUBCASE("Against a wall")
	{
		Ground.WallX = 1.0f;
		Push(glm::vec3(2.0f, 0.0f, 0.0f));
		Play(System, At(0.0f, 0.1f), Ground, 1.45f, Rate);
		// 0.45 s to the wall, and back at half the speed.
		CHECK(IsNear(System.Particles[0].Position, glm::vec3(-0.1f, 0.1f, 0.0f), 0.05f));
		return;
	}
	SUBCASE("Down a slope")
	{
		Ground.Slope = 1.0f;
		Push(glm::vec3(0.0f));
		const glm::vec3 Before = System.Particles[0].Position;
		Play(System, At(0.0f, 0.1f), Ground, 1.0f, Rate);
		// s = g sin(45) t^2 / 2
		CHECK(glm::distance(System.Particles[0].Position, Before) == doctest::Approx(3.5355f).epsilon(0.03));
		CHECK(System.Particles[0].Position.x < Before.x);
		// And stays on one that is rough enough.
		System.Friction = 1.1f;
		System.Particles[0].Velocity = glm::vec3(0.0f);
		const glm::vec3 Rest = System.Particles[0].Position;
		Play(System, At(0.0f, 0.1f), Ground, 1.0f, Rate);
		CHECK(IsNear(System.Particles[0].Position, Rest, 0.01f));
		return;
	}
	// 2 m/s are gone at 5 m/s^2 after 0.4 s and 0.4 m.
	System.Friction = 0.5f;
	Push(glm::vec3(2.0f, 0.0f, 0.0f));
	Play(System, At(0.0f, 0.1f), Ground, 2.0f, Rate);
	CHECK(IsNear(System.Particles[0].Position, glm::vec3(0.4f, 0.1f, 0.0f), 0.03f));
	CHECK(System.Particles[0].RotationRate == doctest::Approx(0.0f));
}

TEST_CASE("What particles collide with, and what they do then")
{
	FTestGround Ground;
	FParticleSystemComponent System = MakeBall(Fall);
	SUBCASE("Rain ends")
	{
		System.Collision = EParticleCollision::End;
		Play(System, At(0.0f, 1.9f), Ground, 0.55f);
		CHECK(System.Particles.size() == 1);
		Play(System, At(0.0f, 1.9f), Ground, 0.1f);
		CHECK(System.Particles.empty());
		Play(System, At(0.0f, 1.9f), Ground, System.Duration);
		CHECK(System.bFinished);
	}
	SUBCASE("One that is made late in its life ends as well")
	{
		System.Collision = EParticleCollision::End;
		UpdateParticles(System, At(0.0f, 1.9f), 3.0f, &Ground);
		CHECK(System.Particles.empty());
	}
	SUBCASE("Nothing by default")
	{
		System.Collision = EParticleCollision::None;
		Play(System, At(0.0f, 1.9f), Ground, 1.0f);
		CHECK(System.Particles[0].Position.y == doctest::Approx(1.9f - 5.0f).epsilon(0.01));
		CHECK(Ground.NumRays == 0);
	}
	SUBCASE("Nothing in the space of the entity")
	{
		System.bLocalSpace = true;
		Play(System, At(0.0f, 1.9f), Ground, 1.0f);
		CHECK(System.Particles[0].Position.y == doctest::Approx(-5.0f).epsilon(0.01));
	}
	SUBCASE("Nothing in other layers")
	{
		System.CollisionLayers = 2;
		Play(System, At(0.0f, 1.9f), Ground, 1.0f);
		CHECK(System.Particles[0].Position.y < 0.0f);
	}
	SUBCASE("A larger one sooner")
	{
		System.CollisionRadius = 2.0f;
		Play(System, At(0.0f, 1.9f), Ground, 6.0f);
		CHECK(System.Particles[0].Position.y == doctest::Approx(0.4f).epsilon(0.01));
	}
	SUBCASE("Without weight it floats away from what it touches")
	{
		System.Acceleration = glm::vec3(0.0f);
		Play(System, At(0.0f, 0.5f), Ground, 0.1f);
		System.Particles[0].Velocity = glm::vec3(0.0f, -1.0f, 0.0f);
		// 0.4 m down, and up again at half the speed.
		Play(System, At(0.0f, 0.5f), Ground, 1.4f);
		CHECK(System.Particles[0].Position.y == doctest::Approx(0.6f).epsilon(0.03));
	}
	SUBCASE("Thousands at once stay above the ground")
	{
		System = MakeBurst(2000);
		System.Shape = EParticleShape::Sphere;
		System.Speed = glm::vec2(1.0f, 20.0f);
		System.Acceleration = Fall;
		System.Collision = EParticleCollision::Bounce;
		System.Size = glm::vec2(0.02f, 0.1f);
		System.MaxParticles = 2000;
		Play(System, At(0.0f, 1.0f), Ground, 3.0f, 30.0f);
		REQUIRE(System.Particles.size() == 2000);
		CHECK(std::all_of(System.Particles.begin(),
						  System.Particles.end(),
						  [](const FParticle& Particle) { return Particle.Position.y > 0.0f; }));
	}
}

TEST_CASE("Particles draw the way they came behind them")
{
	FParticleSystemComponent System = MakeBurst(2);
	System.Speed = glm::vec2(2.0f);
	System.ConeAngle = 0.0f;
	System.Size = glm::vec2(0.1f);
	System.Lifetime = glm::vec2(10.0f);
	System.StartColor = System.EndColor = glm::vec4(1.0f);
	System.FadeIn = 0.0f;
	System.TrailTime = 0.5f;
	System.TrailWidth = 2.0f;
	float Rate = 60.0f;
	SUBCASE("60 frames per second") {}
	SUBCASE("7 frames per second")
	{
		Rate = 7.0f;
	}
	std::vector<FRibbonPoint> Points;
	UpdateTimes(System, Origin, 1.0f / Rate, static_cast<int32>(Rate * 2.0f));
	REQUIRE(System.Particles.size() == 2);
	REQUIRE(System.TrailPoints.size() == 2 * NumParticleTrailPoints);
	AddParticleTrail(System, 1, Origin, Points);
	REQUIRE(Points.size() > 10);
	CHECK(Points.front().bBegins);
	CHECK(IsNear(Points.front().Position, System.Particles[1].Position));
	CHECK(Points.front().Width == doctest::Approx(0.2f));
	CHECK(Points.front().Color.a == doctest::Approx(1.0f));
	// A metre of it: half a second at 2 m/s.
	CHECK(IsNear(Points.back().Position, System.Particles[1].Position - glm::vec3(0.0f, 1.0f, 0.0f), 0.01f));
	CHECK(Points.back().Width == doctest::Approx(0.0f));
	CHECK(Points.back().Color.a == doctest::Approx(0.0f));
	CHECK(std::is_sorted(Points.begin(),
						 Points.end(),
						 [](const FRibbonPoint& A, const FRibbonPoint& B) { return A.Position.y > B.Position.y; }));
	CHECK(std::count_if(Points.begin(), Points.end(), [](const FRibbonPoint& Point) { return Point.bBegins; }) == 1);
	const FBounds Bounds = GetParticleBounds(System, Origin);
	CHECK(Bounds.Min.y < 3.05f);
	CHECK(Bounds.Max.y > 4.0f);

	// The setting can change while it plays, and particles can go.
	System.TrailTime = 1.0f;
	UpdateParticles(System, Origin, 0.25f);
	CHECK(System.TrailPoints.size() == 2 * NumParticleTrailPoints);
	System.Particles[0].Lifetime = 0.1f;
	const glm::vec3 Newest = System.TrailPoints[NumParticleTrailPoints];
	UpdateParticles(System, Origin, 0.001f);
	REQUIRE(System.TrailPoints.size() == NumParticleTrailPoints);
	CHECK(IsNear(System.TrailPoints[0], Newest, 0.2f));
	System.TrailTime = 0.0f;
	UpdateParticles(System, Origin, 0.1f);
	CHECK(System.TrailPoints.empty());
	Points.clear();
	AddParticleTrail(System, 0, Origin, Points);
	CHECK(Points.empty());
}

TEST_CASE("The trail of a particle begins where the particle did, and turns where it bounced")
{
	const FTestGround Ground;
	FParticleSystemComponent System = MakeBall(glm::vec3(0.0f));
	System.TrailTime = 2.0f;
	Play(System, At(0.0f, 1.1f), Ground, 0.1f);
	System.Particles[0].Velocity = glm::vec3(1.0f, -2.0f, 0.0f);
	std::vector<FRibbonPoint> Points;
	AddParticleTrail(System, 0, Origin, Points);
	CHECK(Points.size() <= 2);
	Play(System, At(0.0f, 1.1f), Ground, 1.0f);
	Points.clear();
	AddParticleTrail(System, 0, Origin, Points);
	REQUIRE(Points.size() >= 6);
	CHECK(IsNear(Points.back().Position, glm::vec3(0.0f, 1.1f, 0.0f), 0.05f));
	const auto Lowest =
		std::min_element(Points.begin(),
						 Points.end(),
						 [](const FRibbonPoint& A, const FRibbonPoint& B) { return A.Position.y < B.Position.y; });
	CHECK(Lowest->Position.y < 0.3f);
	CHECK(Lowest->Position.y >= 0.099f);
	CHECK(Lowest->Position.x == doctest::Approx(0.5f).epsilon(0.3));
	CHECK(Points.front().Position.y > Lowest->Position.y + 0.1f);
}

TEST_CASE("Particles that are meshes turn around axes of their own, and keep their size for a while")
{
	FParticleSystemComponent System = MakeBurst(3);
	System.MeshId = 0;
	System.Rotation = glm::vec2(0.0f);
	System.RotationRate = glm::vec2(90.0f);
	System.Lifetime = glm::vec2(4.0f);
	System.EndScale = 0.0f;
	System.ScaleDelay = 0.5f;
	UpdateParticles(System, At(3.0f, 0.0f), 1.0f);
	REQUIRE(System.Particles.size() == 3);
	CHECK_FALSE(IsNear(System.Particles[0].Axis, System.Particles[1].Axis, 0.01f));
	const glm::mat4 Turned = MakeParticleMatrix(System, System.Particles[0], Origin);
	CHECK(IsNear(glm::vec3(Turned[3]), glm::vec3(3.0f, 0.0f, 0.0f)));
	CHECK(glm::determinant(glm::mat3(Turned)) == doctest::Approx(0.125f));
	// By a quarter turn around its axis, which stays where it is.
	const glm::vec3 Axis = System.Particles[0].Axis;
	CHECK(IsNear(glm::mat3(Turned) * Axis, Axis * 0.5f));
	const glm::vec3 Across = glm::normalize(glm::cross(Axis, glm::vec3(0.3f, 0.5f, 0.8f)));
	CHECK(glm::dot(glm::mat3(Turned) * Across, Across) == doctest::Approx(0.0f));
	// Half as large at three quarters of its life.
	UpdateParticles(System, At(3.0f, 0.0f), 2.0f);
	CHECK(glm::length(glm::vec3(MakeParticleMatrix(System, System.Particles[0], Origin)[0])) == doctest::Approx(0.25f));
	// In the space of an entity twice as large.
	System.bLocalSpace = true;
	System.Play();
	const glm::mat4 World = glm::scale(At(3.0f, 0.0f), glm::vec3(2.0f));
	UpdateParticles(System, World, 1.0f);
	REQUIRE_FALSE(System.Particles.empty());
	const glm::mat4 Local = MakeParticleMatrix(System, System.Particles[0], World);
	CHECK(IsNear(glm::vec3(Local[3]), glm::vec3(3.0f, 0.0f, 0.0f)));
	CHECK(glm::length(glm::vec3(Local[0])) == doctest::Approx(1.0f));
}

TEST_CASE("A trail is the way of its entity in the last seconds")
{
	FTrailComponent Trail;
	Trail.Lifetime = 0.5f;
	Trail.Width = 0.4f;
	Trail.EndScale = 0.5f;
	std::vector<FRibbonPoint> Points;
	const auto Get = [&]() -> const std::vector<FRibbonPoint>&
	{
		Points.clear();
		AddTrailRibbon(Trail, Points);
		return Points;
	};
	CHECK(Get().empty());
	float Rate = 60.0f;
	SUBCASE("60 frames per second") {}
	SUBCASE("10 frames per second")
	{
		Rate = 10.0f;
	}
	// 4 m/s along X for a second.
	for (int32 Frame = 0; Frame <= static_cast<int32>(Rate); ++Frame)
	{
		UpdateTrail(Trail, At(4.0f * static_cast<float>(Frame) / Rate, 0.0f), 1.0f / Rate);
	}
	REQUIRE(Get().size() >= 5);
	CHECK(Points.front().bBegins);
	CHECK(IsNear(Points.front().Position, glm::vec3(4.0f, 0.0f, 0.0f)));
	CHECK(Points.front().Width == doctest::Approx(0.4f));
	CHECK(Points.front().Color.a == doctest::Approx(1.0f));
	CHECK(Points.front().Along == 0.0f);
	CHECK(IsNear(Points.back().Position, glm::vec3(2.0f, 0.0f, 0.0f), 0.01f));
	CHECK(Points.back().Width == doctest::Approx(0.2f));
	CHECK(Points.back().Color.a == doctest::Approx(0.0f));
	CHECK(Points.back().Along == doctest::Approx(1.0f));
	CHECK(Points.front().Side == glm::vec3(0.0f));
	const FBounds Bounds = GetRibbonBounds(Points);
	CHECK(Bounds.Min.x < 2.0f);
	CHECK(Bounds.Max.x > 4.0f);

	SUBCASE("It catches up with an entity that stands still")
	{
		for (int32 Frame = 0; Frame < static_cast<int32>(Rate * 0.25f); ++Frame)
		{
			UpdateTrail(Trail, At(4.0f, 0.0f), 1.0f / Rate);
		}
		REQUIRE_FALSE(Get().empty());
		CHECK(Points.back().Position.x > 2.7f);
		for (int32 Frame = 0; Frame < static_cast<int32>(Rate); ++Frame)
		{
			UpdateTrail(Trail, At(4.0f, 0.0f), 1.0f / Rate);
		}
		Get();
		CHECK(std::all_of(Points.begin(),
						  Points.end(),
						  [](const FRibbonPoint& Point)
						  { return IsNear(Point.Position, glm::vec3(4.0f, 0.0f, 0.0f)); }));
	}
	SUBCASE("It stays behind when it is not bEmitting, and a new one begins somewhere else")
	{
		Trail.bEmitting = false;
		UpdateTrail(Trail, At(100.0f, 0.0f), 0.1f);
		REQUIRE_FALSE(Get().empty());
		CHECK(Points.front().Position.x == doctest::Approx(4.0f));
		CHECK(Points.front().Along == doctest::Approx(0.2f).epsilon(0.02));
		Trail.bEmitting = true;
		UpdateTrail(Trail, At(100.0f, 0.0f), 0.01f);
		UpdateTrail(Trail, At(101.0f, 0.0f), 0.01f);
		Get();
		CHECK(std::count_if(Points.begin(), Points.end(), [](const FRibbonPoint& Point) { return Point.bBegins; }) ==
			  2);
		Trail.bEmitting = false;
		UpdateTrail(Trail, Origin, 1.0f);
		CHECK(Trail.Points.empty());
	}
	SUBCASE("It is taken away")
	{
		Trail.Clear();
		UpdateTrail(Trail, At(50.0f, 0.0f), 0.1f);
		UpdateTrail(Trail, At(51.0f, 0.0f), 0.1f);
		CHECK(Get().back().Position.x == doctest::Approx(50.0f));
	}
	SUBCASE("Its texture lies on the way")
	{
		Trail.TextureLength = 2.0f;
		// The same place has the same part of the texture, whole repetitions aside.
		const auto GetAlong = [&](float X)
		{
			Get();
			const auto Found = std::min_element(Points.begin(),
												Points.end(),
												[X](const FRibbonPoint& A, const FRibbonPoint& B)
												{ return std::abs(A.Position.x - X) < std::abs(B.Position.x - X); });
			const float Along = Found->Along + (Found->Position.x - X) / 2.0f;
			return Along - std::floor(Along);
		};
		const float Before = GetAlong(3.5f);
		UpdateTrail(Trail, At(4.5f, 0.0f), 0.1f);
		CHECK(GetAlong(3.5f) == doctest::Approx(Before).epsilon(0.02));
	}
	SUBCASE("Numbers that are none do nothing")
	{
		const float NaN = std::numeric_limits<float>::quiet_NaN();
		const size_t Before = Trail.Points.size();
		UpdateTrail(Trail, At(5.0f, 0.0f), NaN);
		UpdateTrail(Trail, At(5.0f, 0.0f), 0.0f);
		CHECK(Trail.Points.size() == Before);
		UpdateTrail(Trail, At(NaN, 0.0f), 0.01f);
		CHECK(Get().size() >= 2);
		Trail.Lifetime = 0.0f;
		UpdateTrail(Trail, At(5.0f, 0.0f), 0.01f);
		CHECK(Get().empty());
	}
}

TEST_CASE("The trail of a blade is as wide as the blade where it was, and round in few frames")
{
	FTrailComponent Trail;
	Trail.Facing = ETrailFacing::Entity;
	Trail.Width = 1.0f;
	Trail.Lifetime = 1.0f;
	// A quarter turn around Z in 0.2 s, at 20 frames per second: the blade's middle is 1 m from the hand.
	for (int32 Frame = 0; Frame <= 4; ++Frame)
	{
		const float Angle = glm::radians(22.5f * static_cast<float>(Frame));
		const glm::mat4 World =
			glm::translate(glm::rotate(Origin, Angle, glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
		UpdateTrail(Trail, World, 0.05f);
	}
	std::vector<FRibbonPoint> Points;
	AddTrailRibbon(Trail, Points);
	REQUIRE(Points.size() > 12);
	for (const FRibbonPoint& Point : Points)
	{
		CHECK(glm::length(Point.Position) == doctest::Approx(1.0f).epsilon(0.02));
		CHECK(IsNear(Point.Side, glm::normalize(Point.Position), 0.06f));
	}
	// One that turns on the spot leaves a trail as well, unless it faces the camera.
	for (const ETrailFacing Facing : {ETrailFacing::Entity, ETrailFacing::Camera})
	{
		Trail.Clear();
		Trail.Facing = Facing;
		for (int32 Frame = 0; Frame <= 10; ++Frame)
		{
			const float Angle = glm::radians(9.0f * static_cast<float>(Frame));
			UpdateTrail(Trail, glm::rotate(Origin, Angle, glm::vec3(0.0f, 0.0f, 1.0f)), 0.02f);
		}
		CHECK((Trail.Points.size() > 5) == (Facing == ETrailFacing::Entity));
	}
}

TEST_CASE("The entity of a trail that is left behind goes with the last of it")
{
	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Rocket = Scene.CreateEntity("Rocket");
	const FEntity Smoke = Scene.CreateEntity("Smoke");
	REQUIRE(Scene.SetParent(Smoke, Rocket));
	Registry.AddComponent<FTrailComponent>(Smoke).bDestroyWhenFinished = true;
	FParticleUpdateSystem System(Scene);
	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		Registry.GetComponent<FTransformComponent>(Rocket).Position.x += 0.5f;
		System.OnUpdate(Scene, 0.02);
	}
	REQUIRE(Registry.IsValid(Smoke));
	CHECK(Registry.GetComponent<FTrailComponent>(Smoke).Points.size() > 5);
	REQUIRE(Scene.SetParent(Smoke, NullEntity));
	Scene.DestroyEntity(Rocket);
	Registry.GetComponent<FTrailComponent>(Smoke).bEmitting = false;
	System.OnUpdate(Scene, 0.2);
	CHECK(Registry.IsValid(Smoke));
	System.OnUpdate(Scene, 0.5);
	CHECK_FALSE(Registry.IsValid(Smoke));
}

TEST_CASE("The built-in pictures of particles have no edges")
{
	SUBCASE("A dot")
	{
		const FImageData Dot = MakeParticleDot();
		REQUIRE(Dot.IsValid());
		CHECK(Dot.GetPixel(Dot.Width / 2, Dot.Height / 2).A > 250);
		CHECK(Dot.GetPixel(0, 0).A == 0);
		CHECK(Dot.GetPixel(0, Dot.Height / 2).A < 3);
	}
	SUBCASE("Puffs of smoke, all different")
	{
		const FImageData Smoke = MakeSmokePuffs();
		REQUIRE(Smoke.IsValid());
		REQUIRE(Smoke.Height == Smoke.Width);
		const uint32 Size = Smoke.Width / 2;
		const auto GetAlpha = [&](uint32 Puff, uint32 X, uint32 Y)
		{ return static_cast<int32>(Smoke.GetPixel(Puff % 2 * Size + X, Puff / 2 * Size + Y).A); };
		for (uint32 Puff = 0; Puff < 4; ++Puff)
		{
			CAPTURE(Puff);
			CHECK(GetAlpha(Puff, Size / 2, Size / 2) > 150);
			int32 AtEdge = 0;
			int32 NumDifferent = 0;
			for (uint32 Index = 0; Index < Size; ++Index)
			{
				AtEdge = std::max({AtEdge,
								   GetAlpha(Puff, Index, 0),
								   GetAlpha(Puff, Index, Size - 1),
								   GetAlpha(Puff, 0, Index),
								   GetAlpha(Puff, Size - 1, Index)});
				const int32 Next = GetAlpha((Puff + 1) % 4, Index, Size / 4);
				NumDifferent += std::abs(GetAlpha(Puff, Index, Size / 4) - Next) > 5 ? 1 : 0;
			}
			CHECK(AtEdge <= 1);
			CHECK(NumDifferent > static_cast<int32>(Size) / 5);
		}
	}
}

TEST_CASE("Scenes save a particle system's settings, not its particles")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	const FSceneSerializer Serializer(Types, nullptr);
	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Fire");
	FParticleSystemComponent& System = Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Entity);
	System.SpawnRate = 12.0f;
	System.Lifetime = glm::vec2(0.25f, 0.75f);
	System.Shape = EParticleShape::Sphere;
	System.Blend = EParticleBlend::Additive;
	const FJson Before = Serializer.SaveScene(Scene);
	UpdateParticles(Scene, 1.0f);
	REQUIRE_FALSE(System.Particles.empty());
	// What only the engine writes would make every scene in the editor a changed one.
	CHECK(Serializer.SaveScene(Scene) == Before);

	FScene Loaded;
	const FSceneLoadResult Result = Serializer.Load(Loaded, Before);
	REQUIRE(Result.Error.empty());
	CHECK(Result.Warnings.empty());
	const FParticleSystemComponent& Copy =
		Loaded.GetRegistry().GetComponent<FParticleSystemComponent>(Loaded.FindEntityByName("Fire"));
	CHECK(Copy.SpawnRate == 12.0f);
	CHECK(Copy.Lifetime == glm::vec2(0.25f, 0.75f));
	CHECK(Copy.Shape == EParticleShape::Sphere);
	CHECK(Copy.Blend == EParticleBlend::Additive);
	CHECK(Copy.Particles.empty());
}
