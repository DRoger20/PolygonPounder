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

/** How the physics engine treats a body. */
enum class EBodyType : uint8
{
	/** Never moves. Cheapest; use for level geometry. */
	Static,
	/** Moved only by gameplay code (its transform), pushing dynamic bodies out of the way. */
	Kinematic,
	/** Fully simulated: gravity, forces and collisions move it, and the simulation writes its transform. */
	Dynamic,
};

enum class EColliderShape : uint8
{
	Box,
	Sphere,
	/** Capsule aligned with the local Y axis. */
	Capsule,
};

/**
 * Collision shape. Together with an FRigidBodyComponent it creates a physics body; the entity's world scale at
 * creation time is applied to the dimensions (changing the scale later rebuilds the body).
 */
struct FColliderComponent
{
	EColliderShape Shape = EColliderShape::Box;
	/**
	 * Box: half size on each axis. Sphere: x is the radius. Capsule: x is the radius and y the half height of the
	 * cylindrical part (the full height is 2 * y + 2 * x).
	 */
	glm::vec3 HalfExtents{0.5f};
	/** Shape centre relative to the entity origin, in the entity's local space. */
	glm::vec3 Offset{0.0f};
	/** Triggers detect overlaps and report collision events but never push anything. */
	bool bIsTrigger = false;
	float Friction = 0.5f;
	float Restitution = 0.0f;
};

/**
 * Physics body settings. Needs an FColliderComponent on the same entity. For dynamic bodies the velocities are two
 * way: the simulation writes them after every step, and assigning a different value (from gameplay or scripts)
 * applies it to the body. Kinematic bodies are driven by editing their transform instead, which also carries any
 * dynamic bodies resting on them; the velocity fields are ignored for kinematic and static bodies.
 */
struct FRigidBodyComponent
{
	EBodyType Type = EBodyType::Dynamic;
	/** Kilograms, dynamic bodies only. */
	float Mass = 1.0f;
	float LinearDamping = 0.05f;
	float AngularDamping = 0.05f;
	float GravityScale = 1.0f;
	/** Prevents the body from rotating (useful for characters). */
	bool bLockRotation = false;
	/** Metres per second, world space. */
	glm::vec3 LinearVelocity{0.0f};
	/** Radians per second, world space. */
	glm::vec3 AngularVelocity{0.0f};
};

/** Parent/child links. Managed exclusively through FScene to keep both directions consistent. */
struct FHierarchyComponent
{
	FEntity Parent = NullEntity;
	std::vector<FEntity> Children;
};
