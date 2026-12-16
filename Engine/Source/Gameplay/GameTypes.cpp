#include "Gameplay/GameTypes.h"

#include <algorithm>
#include <cmath>

FRotator::FRotator(const FQuat& Rotation)
{
	// Yaw (Y), then pitch (X), then roll (Z), from the outside in: the matrix is Ry * Rx * Rz.
	const glm::mat3 Matrix = glm::mat3_cast(glm::normalize(Rotation));
	const float SinPitch = std::clamp(-Matrix[2][1], -1.0f, 1.0f);
	constexpr float Vertical = 0.99999f;
	Pitch = glm::degrees(std::asin(SinPitch));
	if (std::abs(SinPitch) < Vertical)
	{
		Yaw = glm::degrees(std::atan2(Matrix[2][0], Matrix[2][2]));
		Roll = glm::degrees(std::atan2(Matrix[0][1], Matrix[1][1]));
	}
	else
	{
		// Looking straight up or down, yaw and roll turn around the same axis: all of it is called yaw.
		Yaw = glm::degrees(std::atan2(-Matrix[0][2], Matrix[0][0]));
		Roll = 0.0f;
	}
}

FQuat FRotator::Quaternion() const
{
	return glm::angleAxis(glm::radians(Yaw), FVector(0.0f, 1.0f, 0.0f)) *
		   glm::angleAxis(glm::radians(Pitch), FVector(1.0f, 0.0f, 0.0f)) *
		   glm::angleAxis(glm::radians(Roll), FVector(0.0f, 0.0f, 1.0f));
}
