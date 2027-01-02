#pragma once

#include "Core/CoreTypes.h"
#include "Core/Reflection.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>
#include <string>
#include <vector>

// The names gameplay code uses for the engine's basic types, after Unreal's. World space is the engine's: metres,
// right-handed, +Y up, and what looks "forward" looks down its local -Z axis.
using FString = std::string;
using FVector2D = glm::vec2;
using FVector = glm::vec3;
using FVector4 = glm::vec4;
using FQuat = glm::quat;
/** The standard library's, with its functions: push_back and size, where Unreal's have Add and Num. */
template <typename T>
using TArray = std::vector<T>;
template <typename T>
using TUniquePtr = std::unique_ptr<T>;

/**
 * A rotation as three angles in degrees, applied roll first, then pitch, then yaw, so yaw always turns around the
 * world's up axis and pitch looks up and down from there, as a head does.
 */
struct FRotator
{
	/** Around the X axis: positive looks up. */
	float Pitch = 0.0f;
	/** Around the Y axis: positive turns left. */
	float Yaw = 0.0f;
	/** Around the Z axis: positive tilts to the left. */
	float Roll = 0.0f;

	FRotator() = default;
	FRotator(float InPitch, float InYaw, float InRoll) : Pitch(InPitch), Yaw(InYaw), Roll(InRoll) {}
	/** The angles of a rotation: pitch from -90 to 90, the others from -180 to 180. */
	explicit FRotator(const FQuat& Rotation);

	FQuat Quaternion() const;
	operator FQuat() const { return Quaternion(); }

	/** The direction something with this rotation looks in. */
	FVector Vector() const { return Quaternion() * FVector(0.0f, 0.0f, -1.0f); }

	FRotator operator+(const FRotator& Other) const
	{
		return {Pitch + Other.Pitch, Yaw + Other.Yaw, Roll + Other.Roll};
	}
	FRotator operator*(float Scale) const { return {Pitch * Scale, Yaw * Scale, Roll * Scale}; }
	bool operator==(const FRotator&) const = default;
};

/** An asset that gameplay code holds, such as a sound to play: an id of its kind, or none. */
template <EAssetType Type>
struct TAssetHandle
{
	uint32 Id = InvalidAssetId;

	bool IsValid() const { return Id != InvalidAssetId; }
	bool operator==(const TAssetHandle&) const = default;
};

using FMeshAsset = TAssetHandle<EAssetType::Mesh>;
using FTextureAsset = TAssetHandle<EAssetType::Texture>;
using FEnvironmentAsset = TAssetHandle<EAssetType::Environment>;
using FSoundAsset = TAssetHandle<EAssetType::Sound>;
using FFontAsset = TAssetHandle<EAssetType::Font>;
using FSkeletonAsset = TAssetHandle<EAssetType::Skeleton>;
using FAnimationAsset = TAssetHandle<EAssetType::Animation>;
using FLandscapeAsset = TAssetHandle<EAssetType::Landscape>;
using FMaterialAsset = TAssetHandle<EAssetType::Material>;
