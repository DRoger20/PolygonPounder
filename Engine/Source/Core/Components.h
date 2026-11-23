#pragma once

#include "Core/Entity.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

/** Human readable entity name, used by the editor and by scripting lookups. */
struct FNameComponent
{
	std::string Name;
};

/** Local space transform relative to the parent entity (or the world if there is none). */
struct FTransformComponent
{
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};

	glm::mat4 GetLocalMatrix() const;
};

/** Identifies a mesh registered with the renderer. */
using FMeshId = uint32;
inline constexpr FMeshId InvalidMeshId = 0xFFFFFFFFu;

/**
 * Perspective camera. Engine conventions: right-handed, +Y up, the camera looks down its local -Z axis.
 * The projection uses depth range 0..1 and +Y up in NDC (NVRHI flips the Vulkan viewport itself, so the matrix
 * must not flip Y again).
 */
struct FCameraComponent
{
	float FovYDegrees = 60.0f;
	float NearPlane = 0.1f;
	float FarPlane = 1000.0f;
	glm::vec4 ClearColor{0.05f, 0.06f, 0.08f, 1.0f};

	glm::mat4 GetProjectionMatrix(float AspectRatio) const;
};

/** Infinitely distant light shining along the entity's local -Z axis. */
struct FDirectionalLightComponent
{
	glm::vec3 Color{1.0f};
	float Intensity = 1.0f;
	/** Renders a shadow map for this light (the first light in the scene is the only one that shadows). */
	bool bCastShadows = true;
	/**
	 * Angular diameter of the light source in degrees. Larger values give wider, softer penumbrae that sharpen
	 * where the shadow touches its caster (percentage closer soft shadows). The real sun is about 0.5.
	 */
	float SourceAngleDegrees = 1.5f;
	/** Depth bias in world units along the light direction, fighting shadow acne. */
	float ShadowBias = 0.02f;
};

/** Identifies an image based lighting environment registered with the renderer. */
using FEnvironmentId = uint32;
inline constexpr FEnvironmentId InvalidEnvironmentId = 0xFFFFFFFFu;

/**
 * Image based lighting: diffuse irradiance and specular reflections from an HDR environment map. The first valid
 * one in the scene is used. Add it to any entity; its transform is currently ignored.
 */
struct FEnvironmentComponent
{
	FEnvironmentId EnvironmentId = InvalidEnvironmentId;
	/** Linear multiplier for both lighting and the background. */
	float Intensity = 1.0f;
	/** Draws the environment behind the scene instead of the camera clear colour. */
	bool bDrawBackground = true;
};

/** Identifies a texture registered with the renderer. */
using FTextureId = uint32;
inline constexpr FTextureId InvalidTextureId = 0xFFFFFFFFu;

/**
 * Draws a mesh at the entity's world transform. The surface colour is BaseColor multiplied by the base colour
 * texture (a plain white texture when TextureId is invalid). UVScale tiles the texture.
 */
struct FMeshRendererComponent
{
	FMeshId MeshId = InvalidMeshId;
	glm::vec4 BaseColor{1.0f};
	FTextureId TextureId = InvalidTextureId;
	glm::vec2 UVScale{1.0f};
	/** 0 = dielectric, 1 = metal. */
	float Metallic = 0.0f;
	/** 0 = mirror smooth, 1 = fully rough. Clamped to a small minimum in the shader. */
	float Roughness = 1.0f;
	bool bCastShadows = true;
	bool bReceiveShadows = true;
};

/** Parent/child links. Managed exclusively through FScene to keep both directions consistent. */
struct FHierarchyComponent
{
	FEntity Parent = NullEntity;
	std::vector<FEntity> Children;
};
