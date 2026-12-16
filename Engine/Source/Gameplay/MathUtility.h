#pragma once

#include "Core/CoreTypes.h"
#include "Gameplay/GameTypes.h"

#include <cmath>

/**
 * Random numbers from a seed: the same seed gives the same numbers, on every platform. For what a game must be able to
 * repeat, such as a level made from a seed.
 */
class FRandomStream
{
public:
	/** Seeded from the system's random device. */
	FRandomStream();
	explicit FRandomStream(int32 Seed) { Initialize(Seed); }

	/** Starts over with a seed. */
	void Initialize(int32 Seed);
	int32 GetInitialSeed() const { return InitialSeed; }

	/** From 0 up to 2^32 - 1. */
	uint32 GetUnsignedInt();
	/** From 0 up to, but not including, 1. */
	float GetFraction();
	float FRand() { return GetFraction(); }
	/** From Min up to and including Max; Min when Max is smaller. */
	int32 RandRange(int32 Min, int32 Max);
	/** From Min up to Max. */
	float FRandRange(float Min, float Max) { return Min + (Max - Min) * GetFraction(); }
	bool RandBool() { return (GetUnsignedInt() & 1u) != 0; }
	/** A direction: a vector of length 1, every direction as likely. */
	FVector VRand();

private:
	uint64 State = 0;
	int32 InitialSeed = 0;
};

/**
 * Mathematics for gameplay code, after Unreal's FMath. Angles are in degrees unless a name says radians. FVector and
 * the others are glm's, so glm's functions (glm::length, glm::normalize, glm::dot, glm::cross) work on them as well.
 */
struct FMath
{
	static constexpr float Pi = 3.14159265358979323846f;
	static constexpr float SmallNumber = 1.e-8f;
	static constexpr float KindaSmallNumber = 1.e-4f;

	template <typename T>
	static constexpr T Min(T A, T B)
	{
		return B < A ? B : A;
	}
	template <typename T>
	static constexpr T Max(T A, T B)
	{
		return A < B ? B : A;
	}
	template <typename T>
	static constexpr T Clamp(T Value, T Low, T High)
	{
		return Value < Low ? Low : (High < Value ? High : Value);
	}
	template <typename T>
	static constexpr T Abs(T Value)
	{
		return Value < T(0) ? -Value : Value;
	}
	/** -1, 0 or 1. */
	template <typename T>
	static constexpr T Sign(T Value)
	{
		return Value > T(0) ? T(1) : (Value < T(0) ? T(-1) : T(0));
	}
	template <typename T>
	static constexpr T Square(T Value)
	{
		return Value * Value;
	}
	/** A at 0, B at 1, and in between along a straight line. For numbers, vectors and colours. */
	template <typename T>
	static constexpr T Lerp(const T& A, const T& B, float Alpha)
	{
		return static_cast<T>(A + (B - A) * Alpha);
	}

	static bool IsNearlyEqual(float A, float B, float Tolerance = SmallNumber) { return Abs(A - B) <= Tolerance; }
	static bool IsNearlyZero(float Value, float Tolerance = SmallNumber) { return Abs(Value) <= Tolerance; }

	static constexpr float DegreesToRadians(float Degrees) { return Degrees * (Pi / 180.0f); }
	static constexpr float RadiansToDegrees(float Radians) { return Radians * (180.0f / Pi); }

	static float Sqrt(float Value) { return std::sqrt(Value); }
	/** Of an angle in radians. */
	static float Sin(float Radians) { return std::sin(Radians); }
	static float Cos(float Radians) { return std::cos(Radians); }
	static float Tan(float Radians) { return std::tan(Radians); }
	/** The angle in radians of the point (X, Y), from -Pi to Pi. */
	static float Atan2(float Y, float X) { return std::atan2(Y, X); }
	static int32 FloorToInt(float Value) { return static_cast<int32>(std::floor(Value)); }
	static int32 CeilToInt(float Value) { return static_cast<int32>(std::ceil(Value)); }
	static int32 RoundToInt(float Value) { return static_cast<int32>(std::lround(Value)); }

	/** The same angle from -180 up to 180. */
	static float UnwindDegrees(float Degrees);
	/** How far to turn from angle A to angle B the short way, from -180 up to 180. */
	static float FindDeltaAngleDegrees(float A, float B) { return UnwindDegrees(B - A); }

	/** Maps Value from one range to another, as Lerp does: Value at InRange.x gives OutRange.x. Clamped to OutRange. */
	static float GetMappedRangeValueClamped(const FVector2D& InRange, const FVector2D& OutRange, float Value);

	/**
	 * Moves Current towards Target smoothly, a part of the way that grows with Speed, in a frame of DeltaSeconds: fast
	 * when far, slowing down as it comes near. Speed 0 or less jumps to Target.
	 */
	static float FInterpTo(float Current, float Target, float DeltaSeconds, float Speed);
	static FVector VInterpTo(const FVector& Current, const FVector& Target, float DeltaSeconds, float Speed);
	/** The same for rotations, each angle the short way. */
	static FRotator RInterpTo(const FRotator& Current, const FRotator& Target, float DeltaSeconds, float Speed);
	/** Moves Current towards Target at a constant Speed per second, without passing it. */
	static float FInterpConstantTo(float Current, float Target, float DeltaSeconds, float Speed);
	static FVector VInterpConstantTo(const FVector& Current, const FVector& Target, float DeltaSeconds, float Speed);

	// Random numbers. Each game module (and the program) has its own stream, seeded from the system's random device.

	/** Starts the stream over with a seed, to repeat what follows. */
	static void RandInit(int32 Seed);
	/** From 0 up to, but not including, 1. */
	static float FRand();
	/** From Min up to and including Max. */
	static int32 RandRange(int32 Min, int32 Max);
	/** From Min up to Max. */
	static float FRandRange(float Min, float Max);
	static bool RandBool();
	/** A direction: a vector of length 1, every direction as likely. */
	static FVector VRand();
};
