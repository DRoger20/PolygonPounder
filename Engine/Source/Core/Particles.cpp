#include "Core/Particles.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
/** A shorter Duration is taken as this one, or a frame would have any number of bursts. */
constexpr double MinDuration = 0.01;
/** Particles per second. */
constexpr double MaxSpawnRate = 1.0e6;

/** The random numbers of one particle system. */
class FParticleRandom
{
public:
	explicit FParticleRandom(uint64& InState) : State(InState) {}

	/** From 0 up to, but not including, 1. */
	float GetFraction()
	{
		// SplitMix64, of which a float holds 24 bits below 1.
		State += 0x9E3779B97F4A7C15ull;
		uint64 Value = State;
		Value = (Value ^ (Value >> 30)) * 0xBF58476D1CE4E5B9ull;
		Value = (Value ^ (Value >> 27)) * 0x94D049BB133111EBull;
		return static_cast<float>((Value ^ (Value >> 31)) >> 40) * (1.0f / 16777216.0f);
	}

	float GetBetween(const glm::vec2& Range) { return glm::mix(Range.x, Range.y, GetFraction()); }

	/** A direction up to an angle, as its cosine, away from +Y, each as likely as the others. */
	glm::vec3 GetDirection(float CosAngle)
	{
		const float Y = glm::mix(1.0f, CosAngle, GetFraction());
		const float Across = std::sqrt(std::max(1.0f - Y * Y, 0.0f));
		const float Turn = glm::two_pi<float>() * GetFraction();
		return glm::vec3(std::cos(Turn) * Across, Y, std::sin(Turn) * Across);
	}

private:
	uint64& State;
};

/**
 * What a time does to a particle that drag slows down and something accelerates: the exact solution, so that many short
 * steps lead to the same place as a long one.
 */
struct FParticleMotion
{
	/** What is left of the velocity. */
	float Kept = 1.0f;
	/** Seconds: how far the velocity carries it, and how much velocity acceleration gives. */
	float Seconds = 0.0f;
	/** Seconds squared: how far acceleration carries it. */
	float SecondsSquared = 0.0f;

	FParticleMotion(float Drag, float Time)
	{
		const float Slowed = std::max(Drag, 0.0f) * Time;
		Kept = std::exp(-Slowed);
		if (Slowed > 0.01f)
		{
			Seconds = (1.0f - Kept) / Drag;
			SecondsSquared = (Time - Seconds) / Drag;
		}
		else
		{
			// The same as series, which hold for no drag too.
			Seconds = Time * (1.0f - Slowed / 2.0f + Slowed * Slowed / 6.0f);
			SecondsSquared = Time * Time * (0.5f - Slowed / 6.0f + Slowed * Slowed / 24.0f);
		}
	}

	void Move(FParticle& Particle, const glm::vec3& Acceleration) const
	{
		Particle.Position += Particle.Velocity * Seconds + Acceleration * SecondsSquared;
		Particle.Velocity = Particle.Velocity * Kept + Acceleration * Seconds;
	}
};

/** How much larger a matrix makes things, whatever their direction. */
float GetAverageScale(const glm::mat4& Matrix)
{
	return (glm::length(glm::vec3(Matrix[0])) + glm::length(glm::vec3(Matrix[1])) + glm::length(glm::vec3(Matrix[2]))) /
		   3.0f;
}

/** One update of one system. */
class FParticleUpdate
{
public:
	FParticleUpdate(FParticleSystemComponent& InSystem, const glm::mat4& InWorld, float InDeltaSeconds)
		: System(InSystem), World(InWorld), DeltaSeconds(InDeltaSeconds), Random(InSystem.RandomState),
		  Acceleration(InSystem.Acceleration), CosConeAngle(1.0f)
	{
		if (System.bLocalSpace)
		{
			// Particles are in the entity's space, but fall down in the world.
			const glm::mat3 Linear(World);
			const bool bFlat = std::abs(glm::determinant(Linear)) < 1e-12f;
			Acceleration = bFlat ? glm::vec3(0.0f) : glm::inverse(Linear) * Acceleration;
		}
		CosConeAngle = std::cos(glm::radians(glm::clamp(System.ConeAngle, 0.0f, 180.0f)));
		MaxParticles = static_cast<size_t>(std::clamp(System.MaxParticles, 0, MaxParticlesPerSystem));
		LongestLifetime = std::max(System.Lifetime.x, System.Lifetime.y);
	}

	void Run()
	{
		const glm::vec3 Position(World[3]);
		// Written so that NaN begins anew too.
		const bool bBegins = !(System.Time > 0.0f);
		if (bBegins)
		{
			System.Time = 0.0f;
			System.SpawnDebt = 0.0f;
			System.LastPosition = Position;
		}
		if (System.bParticlesInLocalSpace != System.bLocalSpace)
		{
			System.Particles.clear();
			System.bParticlesInLocalSpace = System.bLocalSpace;
		}
		MoveParticles();
		if (System.bPlaying)
		{
			MakeParticles(DeltaSeconds + (bBegins ? std::max(System.WarmupTime, 0.0f) : 0.0f));
		}
		System.LastPosition = Position;
		System.NumParticles = static_cast<int32>(System.Particles.size());
		const bool bEnded = !System.bPlaying || (!System.bLoop && System.Time >= GetDuration());
		System.bFinished = System.Time > 0.0f && bEnded && System.Particles.empty();
	}

private:
	/** As System.Time has it in the end, so that the two compare. */
	float GetDuration() const { return static_cast<float>(std::max<double>(System.Duration, MinDuration)); }

	double GetSpawnRate() const
	{
		return System.SpawnRate > 0.0f ? std::min<double>(System.SpawnRate, MaxSpawnRate) : 0.0;
	}

	/** Keeps what is left of the next particle when Due of them were. */
	void SetSpawnDebt(double Due) { System.SpawnDebt = static_cast<float>(Due - std::floor(Due)); }

	void MoveParticles()
	{
		const FParticleMotion Motion(System.Drag, DeltaSeconds);
		std::vector<FParticle>& Particles = System.Particles;
		if (Particles.size() > MaxParticles)
		{
			Particles.resize(MaxParticles);
		}
		for (size_t Index = 0; Index < Particles.size();)
		{
			FParticle& Particle = Particles[Index];
			Particle.Age += DeltaSeconds;
			// Written so that a lifetime that is no number ends.
			if (!(Particle.Age < Particle.Lifetime))
			{
				Particle = Particles.back();
				Particles.pop_back();
				continue;
			}
			Motion.Move(Particle, Acceleration);
			Particle.Rotation += Particle.RotationRate * DeltaSeconds;
			++Index;
		}
	}

	/** Goes through the time that has passed, Seconds, run by run, and makes the particles that are still there. */
	void MakeParticles(double Seconds)
	{
		const double Duration = GetDuration();
		double Left = Seconds;
		// Runs whose particles have all ended by now are left out.
		const double NumOldRuns = std::floor((Left - LongestLifetime) / Duration) - 1.0;
		if (System.bLoop && NumOldRuns > 0.0)
		{
			Left -= NumOldRuns * Duration;
			SetSpawnDebt(System.SpawnDebt + GetSpawnRate() * NumOldRuns * Duration);
		}
		while (Left > 0.0)
		{
			if (System.Time >= GetDuration())
			{
				if (!System.bLoop)
				{
					break;
				}
				System.Time = 0.0f;
			}
			if (System.Time == 0.0f)
			{
				for (int32 Count = 0; Count < System.BurstCount && HasRoom(); ++Count)
				{
					MakeParticle(Left);
				}
			}
			const double ToEnd = Duration - System.Time;
			const double Step = std::min(Left, ToEnd);
			MakeSteadyParticles(Left, Step);
			// The end is met exactly, or rounding would add a tiny run.
			System.Time = Left >= ToEnd ? GetDuration() : static_cast<float>(System.Time + Step);
			Left -= Step;
		}
	}

	/** Makes the particles that SpawnRate has due within Step seconds, which began Before seconds ago. */
	void MakeSteadyParticles(double Before, double Step)
	{
		const double Rate = GetSpawnRate();
		if (Rate <= 0.0)
		{
			return;
		}
		const double Debt = System.SpawnDebt;
		const double Due = Debt + Rate * Step;
		// Those that would have ended by now need not be made.
		const double First = std::max(std::ceil(Debt + Rate * (Before - LongestLifetime)), 1.0);
		for (double Number = First; Number <= Due && HasRoom(); Number += 1.0)
		{
			MakeParticle(Before - (Number - Debt) / Rate);
		}
		SetSpawnDebt(Due);
	}

	bool HasRoom() const { return System.Particles.size() < MaxParticles; }

	/** Makes one that began Seconds ago, unless it has ended since. */
	void MakeParticle(double Seconds)
	{
		// It takes its random numbers also if it is not there any more, so that how time is cut into frames does not
		// change the others.
		const float Age = std::max(static_cast<float>(Seconds), 0.0f);
		FParticle Particle;
		Particle.Lifetime = Random.GetBetween(System.Lifetime);
		glm::vec3 Direction(0.0f, 1.0f, 0.0f);
		switch (System.Shape)
		{
			case EParticleShape::Cone:
			{
				const float Turn = glm::two_pi<float>() * Random.GetFraction();
				// The square root spreads them evenly over the disc.
				const float Radius = System.ShapeRadius * std::sqrt(Random.GetFraction());
				Particle.Position = glm::vec3(std::cos(Turn) * Radius, 0.0f, std::sin(Turn) * Radius);
				Direction = Random.GetDirection(CosConeAngle);
				break;
			}
			case EParticleShape::Sphere:
				Direction = Random.GetDirection(-1.0f);
				Particle.Position = Direction * (System.ShapeRadius * std::cbrt(Random.GetFraction()));
				break;
			case EParticleShape::Box:
				for (glm::length_t Axis = 0; Axis < 3; ++Axis)
				{
					Particle.Position[Axis] = System.ShapeSize[Axis] * (Random.GetFraction() - 0.5f);
				}
				break;
		}
		Particle.Velocity = Direction * Random.GetBetween(System.Speed);
		Particle.Size = Random.GetBetween(System.Size);
		Particle.Rotation = glm::radians(Random.GetBetween(System.Rotation));
		Particle.RotationRate = glm::radians(Random.GetBetween(System.RotationRate));
		Particle.Image = Random.GetFraction();
		if (!(Age < Particle.Lifetime))
		{
			return;
		}

		if (!System.bLocalSpace)
		{
			// From where the entity was at that time.
			const glm::vec3 Back = System.LastPosition - glm::vec3(World[3]);
			Particle.Position =
				glm::vec3(World * glm::vec4(Particle.Position, 1.0f)) + Back * std::min(Age / DeltaSeconds, 1.0f);
			Particle.Velocity = glm::mat3(World) * Particle.Velocity;
			Particle.Size *= GetAverageScale(World);
		}
		Particle.Age = Age;
		FParticleMotion(System.Drag, Age).Move(Particle, Acceleration);
		Particle.Rotation += Particle.RotationRate * Age;
		System.Particles.push_back(Particle);
	}

	FParticleSystemComponent& System;
	const glm::mat4& World;
	float DeltaSeconds;
	FParticleRandom Random;
	/** In the space of the particles. */
	glm::vec3 Acceleration;
	float CosConeAngle;
	size_t MaxParticles = 0;
	double LongestLifetime = 0.0;
};

/** True if no particle system on the entity or below it has particles or is going to make any. */
bool HaveParticlesEnded(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	if (Registry.HasComponent<FParticleSystemComponent>(Entity))
	{
		const FParticleSystemComponent& System = Registry.GetComponent<FParticleSystemComponent>(Entity);
		if (!System.bFinished && (System.bPlaying || !System.Particles.empty()))
		{
			return false;
		}
	}
	const std::vector<FEntity>& Children = Scene.GetChildren(Entity);
	return std::all_of(
		Children.begin(), Children.end(), [&Scene](FEntity Child) { return HaveParticlesEnded(Scene, Child); });
}
} // namespace

void UpdateParticles(FParticleSystemComponent& System, const glm::mat4& World, float DeltaSeconds)
{
	if (DeltaSeconds > 0.0f)
	{
		FParticleUpdate(System, World, DeltaSeconds).Run();
	}
}

void UpdateParticles(FScene& Scene, float DeltaSeconds)
{
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, FParticleSystemComponent& System)
		{
			if (System.RandomState == 0)
			{
				System.RandomState = static_cast<uint64>(Entity.Index) + 1;
			}
			UpdateParticles(System, Scene.GetWorldMatrix(Entity), DeltaSeconds);
		});
}

void ResetParticles(FScene& Scene)
{
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[](FEntity, FParticleSystemComponent& System)
		{
			System.Time = 0.0f;
			System.NumParticles = 0;
			System.bFinished = false;
			System.Particles.clear();
			System.RandomState = 0;
		});
}

FParticleSprite
MakeParticleSprite(const FParticleSystemComponent& System, const FParticle& Particle, const glm::mat4& World)
{
	const float Part = glm::clamp(Particle.Age / Particle.Lifetime, 0.0f, 1.0f);
	FParticleSprite Sprite;
	Sprite.Position = Particle.Position;
	Sprite.Size = std::max(Particle.Size * glm::mix(1.0f, System.EndScale, Part), 0.0f);
	Sprite.Stretch = Particle.Velocity * std::max(System.Stretch, 0.0f);
	if (System.bParticlesInLocalSpace)
	{
		Sprite.Position = glm::vec3(World * glm::vec4(Sprite.Position, 1.0f));
		Sprite.Size *= GetAverageScale(World);
		Sprite.Stretch = glm::mat3(World) * Sprite.Stretch;
	}
	Sprite.Color = glm::mix(System.StartColor, System.EndColor, Part);
	Sprite.Color.a *= Part < System.FadeIn ? Part / System.FadeIn : 1.0f;
	Sprite.Color *= glm::vec4(glm::vec3(System.Intensity), 1.0f);
	Sprite.Rotation = Particle.Rotation;

	const glm::ivec2 Grid = GetParticleImageGrid(System);
	const int32 NumImages = Grid.x * Grid.y;
	const float Image = System.Images == EParticleImages::OverLife ? Part : Particle.Image;
	Sprite.Image = std::min(static_cast<int32>(Image * static_cast<float>(NumImages)), NumImages - 1);
	return Sprite;
}

glm::ivec2 GetParticleImageGrid(const FParticleSystemComponent& System)
{
	return glm::clamp(glm::ivec2(System.ImageColumns, System.ImageRows), 1, 256);
}

FBounds GetParticleBounds(const FParticleSystemComponent& System, const glm::mat4& World)
{
	FBounds Bounds;
	bool bFirst = true;
	for (const FParticle& Particle : System.Particles)
	{
		const FParticleSprite Sprite = MakeParticleSprite(System, Particle, World);
		// Up to the corners, however it is turned.
		const glm::vec3 Reach(Sprite.Size * glm::one_over_root_two<float>());
		const glm::vec3 Begin = Sprite.Position - Sprite.Stretch;
		const glm::vec3 Min = glm::min(Sprite.Position, Begin) - Reach;
		const glm::vec3 Max = glm::max(Sprite.Position, Begin) + Reach;
		Bounds.Min = bFirst ? Min : glm::min(Bounds.Min, Min);
		Bounds.Max = bFirst ? Max : glm::max(Bounds.Max, Max);
		bFirst = false;
	}
	return Bounds;
}

void FParticleUpdateSystem::OnUpdate(FScene& Scene, double DeltaSeconds)
{
	UpdateParticles(Scene, static_cast<float>(DeltaSeconds));

	std::vector<FEntity> Ended;
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, const FParticleSystemComponent& System)
		{
			if (System.bDestroyWhenFinished && System.bFinished && HaveParticlesEnded(Scene, Entity))
			{
				Ended.push_back(Entity);
			}
		});
	for (const FEntity Entity : Ended)
	{
		// It may have been below another one.
		if (Scene.GetRegistry().IsValid(Entity))
		{
			Scene.DestroyEntity(Entity);
		}
	}
}
