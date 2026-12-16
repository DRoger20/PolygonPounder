#include "Gameplay/GameTypes.h"

#include <doctest/doctest.h>

#include <cmath>

namespace
{
void CheckNear(const FVector& Actual, const FVector& Expected)
{
	CHECK(Actual.x == doctest::Approx(Expected.x).epsilon(0.001));
	CHECK(Actual.y == doctest::Approx(Expected.y).epsilon(0.001));
	CHECK(Actual.z == doctest::Approx(Expected.z).epsilon(0.001));
}
} // namespace

TEST_CASE("Rotators look up with pitch, left with yaw and tilt left with roll")
{
	CheckNear(FRotator().Vector(), FVector(0.0f, 0.0f, -1.0f));
	CheckNear(FRotator(90.0f, 0.0f, 0.0f).Vector(), FVector(0.0f, 1.0f, 0.0f));
	CheckNear(FRotator(0.0f, 90.0f, 0.0f).Vector(), FVector(-1.0f, 0.0f, 0.0f));
	// Tilting to the left moves what was up to the left.
	CheckNear(FRotator(0.0f, 0.0f, 90.0f).Quaternion() * FVector(0.0f, 1.0f, 0.0f), FVector(-1.0f, 0.0f, 0.0f));
	// Yaw turns around the world's up axis whatever the pitch, so looking up stays looking up.
	CheckNear(FRotator(45.0f, 90.0f, 0.0f).Vector(), FVector(-0.70711f, 0.70711f, 0.0f));
}

TEST_CASE("Rotators survive the way through a quaternion")
{
	for (const float Pitch : {-89.0f, -45.0f, 0.0f, 30.0f, 89.0f})
	{
		for (const float Yaw : {-179.0f, -120.0f, 0.0f, 95.0f, 170.0f})
		{
			for (const float Roll : {-170.0f, -20.0f, 0.0f, 60.0f})
			{
				const FRotator Back(FRotator(Pitch, Yaw, Roll).Quaternion());
				CAPTURE(Pitch);
				CAPTURE(Yaw);
				CAPTURE(Roll);
				CHECK(Back.Pitch == doctest::Approx(Pitch).epsilon(0.001));
				CHECK(Back.Yaw == doctest::Approx(Yaw).epsilon(0.001));
				CHECK(Back.Roll == doctest::Approx(Roll).epsilon(0.001));
			}
		}
	}
}

TEST_CASE("A rotator that looks straight up still gives the same rotation")
{
	for (const float Pitch : {-90.0f, 90.0f})
	{
		const FQuat Rotation = FRotator(Pitch, 35.0f, 20.0f).Quaternion();
		const FQuat Back = FRotator(Rotation).Quaternion();
		CHECK(std::abs(glm::dot(Rotation, Back)) == doctest::Approx(1.0f).epsilon(0.001));
	}
}

TEST_CASE("Rotators add up and scale by angle")
{
	CHECK(FRotator(1.0f, 2.0f, 3.0f) + FRotator(10.0f, 20.0f, 30.0f) == FRotator(11.0f, 22.0f, 33.0f));
	CHECK(FRotator(0.0f, 90.0f, 0.0f) * 0.5f == FRotator(0.0f, 45.0f, 0.0f));
}

TEST_CASE("Asset handles hold an asset or none")
{
	CHECK_FALSE(FSoundAsset().IsValid());
	CHECK(FSoundAsset{3}.IsValid());
	CHECK(FSoundAsset{3} == FSoundAsset{3});
}
