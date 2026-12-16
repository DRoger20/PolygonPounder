#include "Gameplay/MathUtility.h"

#include <random>

namespace
{
FRandomStream& GetStream()
{
	static FRandomStream Stream;
	return Stream;
}
} // namespace

// ---- FRandomStream ----

FRandomStream::FRandomStream()
{
	std::random_device Device;
	Initialize(static_cast<int32>(Device()));
}

void FRandomStream::Initialize(int32 Seed)
{
	InitialSeed = Seed;
	State = static_cast<uint32>(Seed);
}

uint32 FRandomStream::GetUnsignedInt()
{
	// SplitMix64: fast, and good enough for games.
	State += 0x9E3779B97F4A7C15ull;
	uint64 Value = State;
	Value = (Value ^ (Value >> 30)) * 0xBF58476D1CE4E5B9ull;
	Value = (Value ^ (Value >> 27)) * 0x94D049BB133111EBull;
	return static_cast<uint32>((Value ^ (Value >> 31)) >> 32);
}

float FRandomStream::GetFraction()
{
	// 24 bits, all that a float holds below 1.
	return static_cast<float>(GetUnsignedInt() >> 8) * (1.0f / 16777216.0f);
}

int32 FRandomStream::RandRange(int32 Min, int32 Max)
{
	if (Max <= Min)
	{
		return Min;
	}
	const uint64 Count = static_cast<uint64>(static_cast<int64>(Max) - Min + 1);
	const uint64 Offset = (static_cast<uint64>(GetUnsignedInt()) * Count) >> 32;
	return static_cast<int32>(Min + static_cast<int64>(Offset));
}

FVector FRandomStream::VRand()
{
	// A point in the ball, made a direction: every direction is as likely, unlike with a point in the cube.
	while (true)
	{
		const FVector Point(FRandRange(-1.0f, 1.0f), FRandRange(-1.0f, 1.0f), FRandRange(-1.0f, 1.0f));
		const float LengthSquared = glm::dot(Point, Point);
		if (LengthSquared > FMath::KindaSmallNumber && LengthSquared <= 1.0f)
		{
			return Point / std::sqrt(LengthSquared);
		}
	}
}

// ---- FMath ----

float FMath::UnwindDegrees(float Degrees)
{
	float Angle = std::fmod(Degrees + 180.0f, 360.0f);
	if (Angle < 0.0f)
	{
		Angle += 360.0f;
	}
	return Angle - 180.0f;
}

float FMath::GetMappedRangeValueClamped(const FVector2D& InRange, const FVector2D& OutRange, float Value)
{
	const float Span = InRange.y - InRange.x;
	const float Alpha =
		Span != 0.0f ? Clamp((Value - InRange.x) / Span, 0.0f, 1.0f) : (Value >= InRange.y ? 1.0f : 0.0f);
	return Lerp(OutRange.x, OutRange.y, Alpha);
}

float FMath::FInterpTo(float Current, float Target, float DeltaSeconds, float Speed)
{
	const float Distance = Target - Current;
	if (Speed <= 0.0f || Square(Distance) < SmallNumber)
	{
		return Target;
	}
	return Current + Distance * Clamp(DeltaSeconds * Speed, 0.0f, 1.0f);
}

FVector FMath::VInterpTo(const FVector& Current, const FVector& Target, float DeltaSeconds, float Speed)
{
	const FVector Distance = Target - Current;
	if (Speed <= 0.0f || glm::dot(Distance, Distance) < SmallNumber)
	{
		return Target;
	}
	return Current + Distance * Clamp(DeltaSeconds * Speed, 0.0f, 1.0f);
}

FRotator FMath::RInterpTo(const FRotator& Current, const FRotator& Target, float DeltaSeconds, float Speed)
{
	const FRotator Delta(FindDeltaAngleDegrees(Current.Pitch, Target.Pitch),
						 FindDeltaAngleDegrees(Current.Yaw, Target.Yaw),
						 FindDeltaAngleDegrees(Current.Roll, Target.Roll));
	const float Size = Square(Delta.Pitch) + Square(Delta.Yaw) + Square(Delta.Roll);
	if (Speed <= 0.0f || Size < SmallNumber)
	{
		return Target;
	}
	const FRotator Moved = Current + Delta * Clamp(DeltaSeconds * Speed, 0.0f, 1.0f);
	return FRotator(UnwindDegrees(Moved.Pitch), UnwindDegrees(Moved.Yaw), UnwindDegrees(Moved.Roll));
}

float FMath::FInterpConstantTo(float Current, float Target, float DeltaSeconds, float Speed)
{
	const float Distance = Target - Current;
	if (Speed <= 0.0f || Square(Distance) < SmallNumber)
	{
		return Target;
	}
	const float Step = Speed * DeltaSeconds;
	return Current + Clamp(Distance, -Step, Step);
}

FVector FMath::VInterpConstantTo(const FVector& Current, const FVector& Target, float DeltaSeconds, float Speed)
{
	const FVector Delta = Target - Current;
	const float Distance = glm::length(Delta);
	const float Step = Speed * DeltaSeconds;
	if (Speed <= 0.0f || Distance <= Step)
	{
		return Target;
	}
	return Current + Delta * (Step / Distance);
}

void FMath::RandInit(int32 Seed)
{
	GetStream().Initialize(Seed);
}

float FMath::FRand()
{
	return GetStream().FRand();
}

int32 FMath::RandRange(int32 Min, int32 Max)
{
	return GetStream().RandRange(Min, Max);
}

float FMath::FRandRange(float Min, float Max)
{
	return GetStream().FRandRange(Min, Max);
}

bool FMath::RandBool()
{
	return GetStream().RandBool();
}

FVector FMath::VRand()
{
	return GetStream().VRand();
}
