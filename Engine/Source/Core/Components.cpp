#include "Core/Components.h"

#include "Core/Skeleton.h"

#include <glm/gtc/matrix_transform.hpp>

glm::mat4 FTransformComponent::GetLocalMatrix() const
{
	glm::mat4 Matrix = glm::mat4_cast(Rotation);
	Matrix[0] *= Scale.x;
	Matrix[1] *= Scale.y;
	Matrix[2] *= Scale.z;
	Matrix[3] = glm::vec4(Position, 1.0f);
	return Matrix;
}

std::optional<FTransformComponent> FTransformComponent::FromMatrix(const glm::mat4& Matrix)
{
	constexpr float MinScale = 1e-6f;
	for (int32 Column = 0; Column < 4; ++Column)
	{
		if (glm::any(glm::isnan(Matrix[Column])) || glm::any(glm::isinf(Matrix[Column])))
		{
			return std::nullopt;
		}
	}
	if (Matrix[0][3] != 0.0f || Matrix[1][3] != 0.0f || Matrix[2][3] != 0.0f || Matrix[3][3] != 1.0f)
	{
		return std::nullopt;
	}

	// Gram-Schmidt: each axis loses its components along the previous ones, which removes shear.
	FTransformComponent Result;
	glm::vec3 X(Matrix[0]);
	glm::vec3 Y(Matrix[1]);
	glm::vec3 Z(Matrix[2]);
	Result.Scale.x = glm::length(X);
	if (Result.Scale.x < MinScale)
	{
		return std::nullopt;
	}
	X /= Result.Scale.x;
	Y -= glm::dot(X, Y) * X;
	Result.Scale.y = glm::length(Y);
	if (Result.Scale.y < MinScale)
	{
		return std::nullopt;
	}
	Y /= Result.Scale.y;
	Z -= glm::dot(X, Z) * X + glm::dot(Y, Z) * Y;
	Result.Scale.z = glm::length(Z);
	if (Result.Scale.z < MinScale)
	{
		return std::nullopt;
	}
	Z /= Result.Scale.z;
	// A left handed basis is a mirror: a rotation with all scales negated.
	if (glm::dot(glm::cross(X, Y), Z) < 0.0f)
	{
		Result.Scale = -Result.Scale;
		X = -X;
		Y = -Y;
		Z = -Z;
	}
	Result.Position = glm::vec3(Matrix[3]);
	Result.Rotation = glm::normalize(glm::quat_cast(glm::mat3(X, Y, Z)));
	return Result;
}

const glm::mat4* FSkeletonPose::FindBone(std::string_view Name) const
{
	const int32 Bone = Skeleton != nullptr ? Skeleton->FindBone(Name) : -1;
	return Bone >= 0 && static_cast<size_t>(Bone) < BoneToModel.size() ? &BoneToModel[static_cast<size_t>(Bone)]
																	   : nullptr;
}

void FAnimationPlayerComponent::Play(FAnimationId InAnimationId, bool bInLoop)
{
	AnimationId = InAnimationId;
	bLoop = bInLoop;
	bPlaying = true;
	bFinished = false;
	bRestart = true;
	Position = 0.0f;
}

void FParticleSystemComponent::Play()
{
	bPlaying = true;
	bFinished = false;
	Time = 0.0f;
}

glm::mat4 FCameraComponent::GetProjectionMatrix(float AspectRatio) const
{
	return glm::perspectiveRH_ZO(glm::radians(FovYDegrees), AspectRatio, NearPlane, FarPlane);
}

glm::mat4 FCameraView::GetViewProjectionMatrix(float AspectRatio) const
{
	return Camera.GetProjectionMatrix(AspectRatio) * glm::inverse(CameraToWorld);
}
