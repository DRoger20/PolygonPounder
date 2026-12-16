#include "Gameplay/MathUtility.h"

#include <doctest/doctest.h>

#include <limits>
#include <set>
#include <vector>

TEST_CASE("FMath clamps, maps and unwinds as Unreal's does")
{
	CHECK(FMath::Clamp(5, 0, 3) == 3);
	CHECK(FMath::Clamp(-1.0f, 0.0f, 1.0f) == 0.0f);
	CHECK(FMath::Min(2, 3) == 2);
	CHECK(FMath::Max(2.0f, 3.0f) == 3.0f);
	CHECK(FMath::Abs(-4) == 4);
	CHECK(FMath::Sign(-2.0f) == -1.0f);
	CHECK(FMath::Sign(0.0f) == 0.0f);
	CHECK(FMath::Square(3) == 9);
	CHECK(FMath::Lerp(2.0f, 4.0f, 0.25f) == 2.5f);
	CHECK(FMath::Lerp(FVector(0.0f), FVector(2.0f), 0.5f) == FVector(1.0f));
	CHECK(FMath::IsNearlyEqual(1.0f, 1.00005f, FMath::KindaSmallNumber));
	CHECK_FALSE(FMath::IsNearlyZero(0.01f));
	CHECK(FMath::RadiansToDegrees(FMath::DegreesToRadians(30.0f)) == doctest::Approx(30.0f));
	CHECK(FMath::FloorToInt(-1.5f) == -2);
	CHECK(FMath::CeilToInt(1.2f) == 2);
	CHECK(FMath::RoundToInt(2.5f) == 3);

	CHECK(FMath::UnwindDegrees(190.0f) == doctest::Approx(-170.0f));
	CHECK(FMath::UnwindDegrees(-540.0f) == doctest::Approx(-180.0f));
	CHECK(FMath::UnwindDegrees(45.0f) == doctest::Approx(45.0f));
	CHECK(FMath::FindDeltaAngleDegrees(170.0f, -170.0f) == doctest::Approx(20.0f));
	CHECK(FMath::FindDeltaAngleDegrees(-170.0f, 170.0f) == doctest::Approx(-20.0f));

	const FVector2D In(10.0f, 20.0f);
	const FVector2D Out(0.0f, 1.0f);
	CHECK(FMath::GetMappedRangeValueClamped(In, Out, 15.0f) == doctest::Approx(0.5f));
	CHECK(FMath::GetMappedRangeValueClamped(In, Out, 30.0f) == 1.0f);
	CHECK(FMath::GetMappedRangeValueClamped(In, Out, 0.0f) == 0.0f);
	CHECK(FMath::GetMappedRangeValueClamped(FVector2D(1.0f, 1.0f), Out, 1.0f) == 1.0f);
	CHECK(FMath::GetMappedRangeValueClamped(FVector2D(20.0f, 10.0f), Out, 12.0f) == doctest::Approx(0.8f));
}

TEST_CASE("Interpolation moves towards a target, smoothly or steadily, without passing it")
{
	CHECK(FMath::FInterpTo(0.0f, 10.0f, 0.1f, 5.0f) == doctest::Approx(5.0f));
	CHECK(FMath::FInterpTo(0.0f, 10.0f, 1.0f, 5.0f) == 10.0f);
	CHECK(FMath::FInterpTo(0.0f, 10.0f, 0.1f, 0.0f) == 10.0f);
	CHECK(FMath::FInterpConstantTo(0.0f, 10.0f, 0.5f, 4.0f) == doctest::Approx(2.0f));
	CHECK(FMath::FInterpConstantTo(9.0f, 10.0f, 0.5f, 4.0f) == 10.0f);
	CHECK(FMath::FInterpConstantTo(10.0f, 0.0f, 0.5f, 4.0f) == doctest::Approx(8.0f));

	const FVector Halfway = FMath::VInterpTo(FVector(0.0f), FVector(4.0f, 0.0f, 0.0f), 0.25f, 2.0f);
	CHECK(Halfway.x == doctest::Approx(2.0f));
	const FVector Steady = FMath::VInterpConstantTo(FVector(0.0f), FVector(0.0f, 0.0f, 10.0f), 1.0f, 3.0f);
	CHECK(Steady.z == doctest::Approx(3.0f));
	CHECK(FMath::VInterpConstantTo(FVector(0.0f), FVector(1.0f), 1.0f, 3.0f) == FVector(1.0f));

	// Rotations go the short way round.
	const FRotator Turned = FMath::RInterpTo(FRotator(0.0f, 170.0f, 0.0f), FRotator(0.0f, -170.0f, 0.0f), 0.25f, 2.0f);
	CHECK(Turned.Yaw == doctest::Approx(-180.0f));
	CHECK(FMath::RInterpTo(FRotator(), FRotator(10.0f, 0.0f, 0.0f), 0.1f, 0.0f).Pitch == 10.0f);
}

TEST_CASE("Random streams repeat from their seed and stay in their ranges")
{
	FRandomStream A(42);
	FRandomStream B(42);
	FRandomStream C(43);
	CHECK(A.GetInitialSeed() == 42);
	std::vector<uint32> FromA;
	std::vector<uint32> FromC;
	for (int Index = 0; Index < 8; ++Index)
	{
		const uint32 Value = A.GetUnsignedInt();
		CHECK(Value == B.GetUnsignedInt());
		FromA.push_back(Value);
		FromC.push_back(C.GetUnsignedInt());
	}
	CHECK(FromA != FromC);
	A.Initialize(42);
	CHECK(A.GetUnsignedInt() == FromA.front());

	std::set<int32> Seen;
	bool bTrue = false;
	bool bFalse = false;
	for (int Index = 0; Index < 1000; ++Index)
	{
		const float Fraction = A.GetFraction();
		CHECK((Fraction >= 0.0f && Fraction < 1.0f));
		const float Ranged = A.FRandRange(-2.0f, 3.0f);
		CHECK((Ranged >= -2.0f && Ranged <= 3.0f));
		const int32 Die = A.RandRange(1, 6);
		CHECK((Die >= 1 && Die <= 6));
		Seen.insert(Die);
		(A.RandBool() ? bTrue : bFalse) = true;
		const FVector Direction = A.VRand();
		CHECK(glm::length(Direction) == doctest::Approx(1.0f));
	}
	CHECK(Seen.size() == 6);
	CHECK((bTrue && bFalse));
	CHECK(A.RandRange(5, 5) == 5);
	CHECK(A.RandRange(5, 1) == 5);
	const int32 Wide = A.RandRange(std::numeric_limits<int32>::min(), std::numeric_limits<int32>::max());
	(void)Wide;

	// The shared stream repeats too once seeded.
	FMath::RandInit(7);
	const float First = FMath::FRand();
	const int32 Second = FMath::RandRange(0, 100);
	FMath::RandInit(7);
	CHECK(FMath::FRand() == First);
	CHECK(FMath::RandRange(0, 100) == Second);
	CHECK(FMath::FRandRange(1.0f, 2.0f) >= 1.0f);
	(void)FMath::RandBool();
	CHECK(glm::length(FMath::VRand()) == doctest::Approx(1.0f));
}
