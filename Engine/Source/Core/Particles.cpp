#include "Core/Particles.h"

#include "Core/PhysicsTypes.h"
#include "Core/Trails.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
/** A shorter Duration is taken as this one, or a frame would have any number of bursts. */
constexpr double MinDuration = 0.01;
/** Particles per second. */
constexpr double MaxSpawnRate = 1.0e6;
/** Seconds: the ways of particles that collide are looked at in straight pieces that are no longer. */
constexpr float MaxCollisionStep = 1.0f / 30.0f;
/** In one of those. What is caught between surfaces loses the rest of the step. */
constexpr int32 MaxHitsPerStep = 6;
/** Metres per second: what would leave the ground slower than this stays on it. */
constexpr float MinReboundSpeed = 0.2f;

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

/** How large a particle is at its age. */
float GetParticleSize(const FParticleSystemComponent& System, const FParticle& Particle)
{
	const float Part = glm::clamp(Particle.Age / Particle.Lifetime, 0.0f, 1.0f);
	const float Delay = glm::clamp(System.ScaleDelay, 0.0f, 1.0f);
	const float Changed = Part > Delay ? (Part - Delay) / (1.0f - Delay) : 0.0f;
	return std::max(Particle.Size * glm::mix(1.0f, System.EndScale, Changed), 0.0f);
}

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
	FParticleUpdate(FParticleSystemComponent& InSystem,
					const glm::mat4& InWorld,
					float InDeltaSeconds,
					const IPhysicsWorld* InPhysics)
		: System(InSystem), World(InWorld), DeltaSeconds(InDeltaSeconds), Random(InSystem.RandomState),
		  Acceleration(InSystem.Acceleration), CosConeAngle(1.0f),
		  Physics(InSystem.bLocalSpace || InSystem.Collision == EParticleCollision::None ? nullptr : InPhysics)
	{
		// Written so that NaN is no trail.
		TrailStep = System.TrailTime > 0.0f ? System.TrailTime / static_cast<float>(NumParticleTrailPoints - 1) : 0.0f;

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
		if (System.PointsTrailTime != System.TrailTime)
		{
			// Those that there are have no trail, or one of another length: it begins anew where they are.
			System.PointsTrailTime = System.TrailTime;
			System.TrailPoints.clear();
			for (size_t Index = 0; HasTrails() && Index < System.Particles.size(); ++Index)
			{
				BeginTrail(System.Particles[Index].Position);
			}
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

	bool HasTrails() const { return TrailStep > 0.0f; }

	/** The trail of a particle that is added. */
	void BeginTrail(const glm::vec3& Position)
	{
		System.TrailPoints.insert(System.TrailPoints.end(), NumParticleTrailPoints, Position);
	}

	/** Takes a particle away, and puts the last one in its place. */
	void Remove(size_t Index)
	{
		System.Particles[Index] = System.Particles.back();
		System.Particles.pop_back();
		if (HasTrails())
		{
			const auto End = System.TrailPoints.end();
			std::copy(End - NumParticleTrailPoints,
					  End,
					  System.TrailPoints.begin() + static_cast<std::ptrdiff_t>(Index * NumParticleTrailPoints));
			System.TrailPoints.erase(End - NumParticleTrailPoints, End);
		}
	}

	float GetCollisionRadius(const FParticle& Particle) const
	{
		// Something, or it would fall through the surface that it lies on.
		return std::max(GetParticleSize(System, Particle) * System.CollisionRadius, 0.002f);
	}

	bool FindSurface(const glm::vec3& From, const glm::vec3& Direction, float Distance, FRaycastHit& OutHit) const
	{
		// At no distance it is inside of something.
		return Physics->Raycast(From, Direction, Distance, OutHit, NullEntity, System.CollisionLayers) &&
			   OutHit.Distance > 0.0f && glm::dot(OutHit.Normal, Direction) < 0.0f;
	}

	/** What a surface leaves of a velocity into it, whose part along it loses as much as Friction says. */
	void HitSurface(FParticle& Particle, const glm::vec3& Normal) const
	{
		const float Speed = -glm::dot(Particle.Velocity, Normal);
		const bool bPressed = glm::dot(Acceleration, Normal) < 0.0f;
		if (Speed <= 0.0f)
		{
			// It is only about to fall onto what it touches already.
			if (Speed > -MinReboundSpeed && bPressed)
			{
				Particle.Ground = Normal;
			}
			return;
		}
		const float Before = glm::length(Particle.Velocity);
		float Rebound = glm::clamp(System.Bounce, 0.0f, 1.0f) * Speed;
		if (Rebound < MinReboundSpeed && bPressed)
		{
			Rebound = 0.0f;
			Particle.Ground = Normal;
		}
		glm::vec3 Along = Particle.Velocity + Normal * Speed;
		const float AlongSpeed = glm::length(Along);
		const float Lost = std::max(System.Friction, 0.0f) * (Speed + Rebound);
		Along *= AlongSpeed > Lost ? 1.0f - Lost / AlongSpeed : 0.0f;
		Particle.Velocity = Along + Normal * Rebound;
		Particle.RotationRate *= glm::length(Particle.Velocity) / Before;
	}

	/** One that lies on something moves along it for Seconds. False if there is nothing below it any more. */
	bool Slide(FParticle& Particle, float Seconds) const
	{
		const float Radius = GetCollisionRadius(Particle);
		FRaycastHit Hit;
		if (glm::dot(Acceleration, Particle.Ground) >= 0.0f ||
			!FindSurface(Particle.Position, -Particle.Ground, Radius * 1.5f + 0.02f, Hit))
		{
			Particle.Ground = glm::vec3(0.0f);
			return false;
		}
		Particle.Ground = Hit.Normal;
		const float Weight = glm::dot(Acceleration, Hit.Normal);
		const glm::vec3 Along = Particle.Velocity - Hit.Normal * glm::dot(Particle.Velocity, Hit.Normal);
		const FParticleMotion Motion(System.Drag, Seconds);
		const glm::vec3 Free = Along * Motion.Kept + (Acceleration - Hit.Normal * Weight) * Motion.Seconds;
		const float FreeSpeed = glm::length(Free);
		const float Lost = std::max(System.Friction, 0.0f) * std::abs(Weight) * Seconds;
		// Within the step it may have come to rest.
		const float Moving = Lost > FreeSpeed ? FreeSpeed / Lost : 1.0f;
		const glm::vec3 After = Lost < FreeSpeed ? Free * (1.0f - Lost / FreeSpeed) : glm::vec3(0.0f);
		const float Before = glm::length(Along);
		Particle.RotationRate *= Before > 1e-6f ? std::min(glm::length(After) / Before, 1.0f) : 0.0f;
		Particle.Velocity = After;
		Particle.Position = Hit.Position + Hit.Normal * Radius;

		const glm::vec3 Way = (Along + After) * (0.5f * Seconds * Moving);
		const float Length = glm::length(Way);
		if (Length > 1e-6f)
		{
			const glm::vec3 Direction = Way / Length;
			FRaycastHit Wall;
			if (FindSurface(Particle.Position, Direction, Length + Radius, Wall))
			{
				const float Room = Wall.Distance + Radius / glm::dot(Direction, Wall.Normal);
				Particle.Position += Direction * glm::clamp(Room, 0.0f, Length);
				const glm::vec3 Ground = Particle.Ground;
				HitSurface(Particle, Wall.Normal);
				Particle.Ground = Ground;
			}
			else
			{
				Particle.Position += Way;
			}
		}
		return true;
	}

	/** Moves one past what it collides with, for no longer than MaxCollisionStep. False if it ends there. */
	bool MoveColliding(FParticle& Particle, float Seconds) const
	{
		float Left = Seconds;
		for (int32 Hits = 0; Hits < MaxHitsPerStep && Left > 0.0f; ++Hits)
		{
			if (Particle.Ground != glm::vec3(0.0f) && Slide(Particle, Left))
			{
				return true;
			}
			FParticle Next = Particle;
			FParticleMotion(System.Drag, Left).Move(Next, Acceleration);
			const glm::vec3 Way = Next.Position - Particle.Position;
			const float Length = glm::length(Way);
			const float Radius = GetCollisionRadius(Particle);
			const glm::vec3 Direction = Way / std::max(Length, 1e-9f);
			FRaycastHit Hit;
			if (!(Length > 1e-6f) || !FindSurface(Particle.Position, Direction, Length + Radius, Hit))
			{
				Particle = Next;
				return true;
			}
			// Where its edge touches the surface, which one that comes flat along it does long before its middle.
			const float Room = Hit.Distance + Radius / glm::dot(Direction, Hit.Normal);
			if (Room >= Length)
			{
				Particle = Next;
				return true;
			}
			if (System.Collision == EParticleCollision::End)
			{
				return false;
			}
			const float Part = glm::clamp(Room / Length, 0.0f, 1.0f);
			// One that came along a surface too flat to be seen to touch it is in it by now, and is put onto it.
			const float Depth = Radius + Hit.Distance * glm::dot(Direction, Hit.Normal);
			const glm::vec3 Position =
				Particle.Position + (Room < 0.0f ? Hit.Normal * std::max(Depth, 0.0f) : Way * Part);
			FParticleMotion(System.Drag, Left * Part).Move(Particle, Acceleration);
			Particle.Position = Position;
			HitSurface(Particle, Hit.Normal);
			Left -= Left * Part;
		}
		return true;
	}

	/** Moves one on by Seconds, and its age with it. False if it ends, from what it hits. */
	bool Move(FParticle& Particle, float Seconds) const
	{
		bool bGoesOn = true;
		if (Physics == nullptr)
		{
			FParticleMotion(System.Drag, Seconds).Move(Particle, Acceleration);
			Particle.Rotation += Particle.RotationRate * Seconds;
			Particle.Age += Seconds;
			return true;
		}
		const int32 NumSteps = static_cast<int32>(std::ceil(Seconds / MaxCollisionStep));
		const float Step = Seconds / static_cast<float>(NumSteps);
		for (int32 Count = 0; Count < NumSteps && bGoesOn; ++Count)
		{
			bGoesOn = MoveColliding(Particle, Step);
			Particle.Rotation += Particle.RotationRate * Step;
			Particle.Age += Step;
		}
		return bGoesOn;
	}

	/**
	 * Moves one to an age, by way of the places that its trail goes through: where it was at each whole number of
	 * TrailSteps, however long frames are. Trail is its first one, or null without trails.
	 */
	bool MoveToAge(FParticle& Particle, glm::vec3* Trail, float Age) const
	{
		if (Trail != nullptr)
		{
			for (float Number = std::floor(Particle.Age / TrailStep) + 1.0f; Number * TrailStep <= Age; Number += 1.0f)
			{
				if (!Move(Particle, std::max(Number * TrailStep - Particle.Age, 1e-6f)))
				{
					return false;
				}
				std::copy_backward(Trail, Trail + NumParticleTrailPoints - 1, Trail + NumParticleTrailPoints);
				Trail[0] = Particle.Position;
			}
		}
		const float Left = Age - Particle.Age;
		const bool bGoesOn = !(Left > 0.0f) || Move(Particle, Left);
		Particle.Age = Age;
		return bGoesOn;
	}

	glm::vec3* FindTrail(size_t Index)
	{
		return HasTrails() ? &System.TrailPoints[Index * NumParticleTrailPoints] : nullptr;
	}

	void MoveParticles()
	{
		const FParticleMotion Motion(System.Drag, DeltaSeconds);
		std::vector<FParticle>& Particles = System.Particles;
		if (Particles.size() > MaxParticles)
		{
			Particles.resize(MaxParticles);
			System.TrailPoints.resize(HasTrails() ? MaxParticles * NumParticleTrailPoints : 0);
		}
		const bool bSimple = Physics == nullptr && !HasTrails();
		for (size_t Index = 0; Index < Particles.size();)
		{
			FParticle& Particle = Particles[Index];
			const float Age = Particle.Age + DeltaSeconds;
			// Written so that a lifetime that is no number ends.
			if (!(Age < Particle.Lifetime))
			{
				Remove(Index);
				continue;
			}
			if (bSimple)
			{
				// As MoveToAge does it, for 100,000 of them.
				Motion.Move(Particle, Acceleration);
				Particle.Rotation += Particle.RotationRate * DeltaSeconds;
				Particle.Age = Age;
			}
			else if (!MoveToAge(Particle, FindTrail(Index), Age))
			{
				Remove(Index);
				continue;
			}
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
		if (System.MeshId != InvalidMeshId)
		{
			Particle.Axis = Random.GetDirection(-1.0f);
		}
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
		System.Particles.push_back(Particle);
		if (HasTrails())
		{
			BeginTrail(Particle.Position);
		}
		const size_t Index = System.Particles.size() - 1;
		if (!MoveToAge(System.Particles[Index], FindTrail(Index), Age))
		{
			Remove(Index);
		}
	}

	FParticleSystemComponent& System;
	const glm::mat4& World;
	float DeltaSeconds;
	FParticleRandom Random;
	/** In the space of the particles. */
	glm::vec3 Acceleration;
	float CosConeAngle;
	/** Null if they go through everything. */
	const IPhysicsWorld* Physics;
	/** Seconds between two places that a particle's trail goes through; 0 without trails. */
	float TrailStep = 0.0f;
	size_t MaxParticles = 0;
	double LongestLifetime = 0.0;
};

/** True if no particle system or trail on the entity or below it shows something or is going to. */
bool HaveParticlesEnded(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	if (const FTrailComponent* const Trail = Registry.FindComponent<FTrailComponent>(Entity);
		Trail != nullptr && !Trail->Points.empty())
	{
		return false;
	}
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

void UpdateParticles(FParticleSystemComponent& System,
					 const glm::mat4& World,
					 float DeltaSeconds,
					 const IPhysicsWorld* Physics)
{
	if (DeltaSeconds > 0.0f)
	{
		FParticleUpdate(System, World, DeltaSeconds, Physics).Run();
	}
}

void UpdateParticles(FScene& Scene, float DeltaSeconds, const IPhysicsWorld* Physics)
{
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, FParticleSystemComponent& System)
		{
			if (System.RandomState == 0)
			{
				System.RandomState = static_cast<uint64>(Entity.Index) + 1;
			}
			UpdateParticles(System, Scene.GetWorldMatrix(Entity), DeltaSeconds, Physics);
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
			System.TrailPoints.clear();
			System.RandomState = 0;
		});
}

FParticleSprite
MakeParticleSprite(const FParticleSystemComponent& System, const FParticle& Particle, const glm::mat4& World)
{
	const float Part = glm::clamp(Particle.Age / Particle.Lifetime, 0.0f, 1.0f);
	FParticleSprite Sprite;
	Sprite.Position = Particle.Position;
	Sprite.Size = GetParticleSize(System, Particle);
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

glm::mat4 MakeParticleMatrix(const FParticleSystemComponent& System, const FParticle& Particle, const glm::mat4& World)
{
	glm::mat4 Matrix = glm::rotate(
		glm::translate(glm::mat4(1.0f), Particle.Position), Particle.Rotation, glm::normalize(Particle.Axis));
	Matrix = glm::scale(Matrix, glm::vec3(GetParticleSize(System, Particle)));
	return System.bParticlesInLocalSpace ? World * Matrix : Matrix;
}

void AddParticleTrail(const FParticleSystemComponent& System,
					  size_t Particle,
					  const glm::mat4& World,
					  std::vector<FRibbonPoint>& OutPoints)
{
	const size_t First = Particle * NumParticleTrailPoints;
	if (!(System.TrailTime > 0.0f) || First + NumParticleTrailPoints > System.TrailPoints.size())
	{
		return;
	}
	const FParticle& Owner = System.Particles[Particle];
	const FParticleSprite Sprite = MakeParticleSprite(System, Owner, World);
	const float Step = System.TrailTime / static_cast<float>(NumParticleTrailPoints - 1);
	// How long ago it was at the first point.
	const float SinceFirst = glm::clamp(Owner.Age - std::floor(Owner.Age / Step) * Step, 0.0f, Step);
	const auto Add = [&](const glm::vec3& Position, float Part, bool bBegins)
	{
		FRibbonPoint& Point = OutPoints.emplace_back();
		Point.Position = Position;
		Point.Width = Sprite.Size * std::max(System.TrailWidth, 0.0f) * (1.0f - Part);
		Point.Color = glm::max(Sprite.Color, glm::vec4(0.0f));
		Point.Color.a *= 1.0f - Part;
		Point.Along = Part;
		Point.bBegins = bBegins;
	};
	const auto GetPlace = [&](int32 Index)
	{
		const glm::vec3& Place = System.TrailPoints[First + static_cast<size_t>(Index)];
		return System.bParticlesInLocalSpace ? glm::vec3(World * glm::vec4(Place, 1.0f)) : Place;
	};
	Add(Sprite.Position, 0.0f, true);
	for (int32 Index = 0; Index < NumParticleTrailPoints - 1; ++Index)
	{
		const float Ago = SinceFirst + static_cast<float>(Index) * Step;
		// Before it began it was nowhere.
		if (Ago > Owner.Age + Step * 0.01f)
		{
			return;
		}
		Add(GetPlace(Index), std::min(Ago / System.TrailTime, 1.0f), false);
	}
	// The end is between the last two.
	const glm::vec3 End =
		glm::mix(GetPlace(NumParticleTrailPoints - 2), GetPlace(NumParticleTrailPoints - 1), 1.0f - SinceFirst / Step);
	Add(End, 1.0f, false);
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
		const glm::vec3 Reach(Sprite.Size * (System.MeshId != InvalidMeshId ? glm::root_three<float>() * 0.5f
																			: glm::one_over_root_two<float>()));
		const glm::vec3 Begin = Sprite.Position - Sprite.Stretch;
		const glm::vec3 Min = glm::min(Sprite.Position, Begin) - Reach;
		const glm::vec3 Max = glm::max(Sprite.Position, Begin) + Reach;
		Bounds.Min = bFirst ? Min : glm::min(Bounds.Min, Min);
		Bounds.Max = bFirst ? Max : glm::max(Bounds.Max, Max);
		bFirst = false;
	}
	std::vector<FRibbonPoint> Ribbon;
	for (size_t Index = 0; Index < System.Particles.size() && !System.TrailPoints.empty(); ++Index)
	{
		AddParticleTrail(System, Index, World, Ribbon);
	}
	if (!Ribbon.empty())
	{
		const FBounds Trails = GetRibbonBounds(Ribbon);
		Bounds = FBounds{glm::min(Bounds.Min, Trails.Min), glm::max(Bounds.Max, Trails.Max)};
	}
	return Bounds;
}

FParticleUpdateSystem::FParticleUpdateSystem(FScene& Scene, const IPhysicsWorld* InPhysics) : Physics(InPhysics)
{
	ResetParticles(Scene);
	ResetTrails(Scene);
}

void FParticleUpdateSystem::OnUpdate(FScene& Scene, double DeltaSeconds)
{
	UpdateParticles(Scene, static_cast<float>(DeltaSeconds), Physics);
	UpdateTrails(Scene, static_cast<float>(DeltaSeconds));

	std::vector<FEntity> Ended;
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, const FParticleSystemComponent& System)
		{
			if (System.bDestroyWhenFinished && System.bFinished && HaveParticlesEnded(Scene, Entity))
			{
				Ended.push_back(Entity);
			}
		});
	Scene.GetRegistry().ForEach<FTrailComponent>(
		[&](FEntity Entity, const FTrailComponent& Trail)
		{
			if (Trail.bDestroyWhenFinished && !Trail.bEmitting && HaveParticlesEnded(Scene, Entity))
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
