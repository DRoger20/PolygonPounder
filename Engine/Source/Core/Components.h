#pragma once

#include "Core/Entity.h"
#include "Core/Reflection.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FSkeleton;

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

	/**
	 * The transform whose matrix is closest to Matrix: shear (which a non-uniformly scaled, rotated parent can produce)
	 * is dropped, and a mirroring matrix gets negative scales. Returns nullopt for a matrix that is not finite, has a
	 * projective part, or flattens an axis to (nearly) nothing.
	 */
	static std::optional<FTransformComponent> FromMatrix(const glm::mat4& Matrix);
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

/** What a camera sees: where it is, and the settings of a camera entity (FScene::GetCameraView) or a tool's camera. */
struct FCameraView
{
	/** Camera to world transform. The camera looks down its local -Z with +Y up, like a camera entity. */
	glm::mat4 CameraToWorld{1.0f};
	/** Projection settings and clear colour, as a camera component holds them. */
	FCameraComponent Camera;

	/** From the world to the clip space of an image of this aspect ratio. */
	glm::mat4 GetViewProjectionMatrix(float AspectRatio) const;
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
	/**
	 * How far in front of the camera shadows end, in metres. The shorter, the sharper they are, since the shadow maps
	 * are spread over this distance. Small scenes, which a single map covers, have shadows at any distance.
	 */
	float ShadowDistance = 200.0f;
};

/**
 * A light that shines all around from where the entity is, such as a bulb or a torch, after Unreal's. The entity's
 * scale does not change it. It gives no light behind what its shadows are cast by, but it is not seen itself: give the
 * entity a mesh that glows (FMeshRendererComponent::EmissiveColor) and casts no shadow for that.
 */
struct FPointLightComponent
{
	glm::vec3 Color{1.0f};
	/**
	 * How much light it gives. At 1 metre, a surface gets as much as from a directional light of this intensity, and
	 * that falls with the square of the distance: a fourth at 2 metres, a hundredth at 10.
	 */
	float Intensity = 10.0f;
	/**
	 * Metres from the light to where nothing of it is left. It fades out towards there, sooner than real light. Larger
	 * ones take longer to draw, so it should be no more than what looks right.
	 */
	float AttenuationRadius = 10.0f;
	/** The size of what shines, in metres: the larger, the softer its shadows and the wider its reflections. */
	float SourceRadius = 0.05f;
	/** What is in its way casts shadows. Lights without cost a lot less. */
	bool bCastShadows = true;
	/** Depth bias in metres, against surfaces that shadow themselves. */
	float ShadowBias = 0.02f;
};

/** A light that shines in a cone along the entity's local -Z axis, such as a torch or a stage light, after Unreal's. */
struct FSpotLightComponent
{
	glm::vec3 Color{1.0f};
	/** As a point light's, along the middle of the cone. */
	float Intensity = 10.0f;
	/** As a point light's: the length of the cone. */
	float AttenuationRadius = 10.0f;
	/** Degrees from the middle of the cone up to where it shines with all of its intensity. */
	float InnerConeAngle = 25.0f;
	/** Degrees from the middle of the cone to its edge, up to 80: from the inner angle on it gets darker. */
	float OuterConeAngle = 35.0f;
	/** As a point light's. */
	float SourceRadius = 0.05f;
	bool bCastShadows = true;
	/** Depth bias in metres, against surfaces that shadow themselves. */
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

/**
 * Fog over the whole scene, also over the sky behind it. It is as dense as Density at the height of its entity, and
 * thinner above and denser below that. What is farther away has more of the fog's colour, until there is nothing else.
 * The first one in the scene is used, and only the height of its entity matters.
 */
struct FFogComponent
{
	/** Linear, as bright as it is where there is nothing but fog: no light shines on it. */
	glm::vec3 Color{0.5f, 0.6f, 0.75f};
	/**
	 * How much of what is behind it a metre of fog hides: at 0.01, what is 100 m away has two thirds of the fog's
	 * colour.
	 */
	float Density = 0.005f;
	/** How fast it gets thinner upwards: by two thirds in 1 / HeightFalloff metres. 0 for the same at all heights. */
	float HeightFalloff = 0.05f;
	/** What is nearer to the camera than this has none, in metres. */
	float StartDistance = 0.0f;
	/** From 0 to 1: less than 1 keeps the sky and far mountains visible. */
	float MaxOpacity = 1.0f;
	/** How much of the directional light's colour the fog has where one looks towards that light. */
	float SunGlow = 0.3f;
};

/** Identifies a material registered with the renderer. */
using FMaterialId = uint32;
inline constexpr FMaterialId InvalidMaterialId = 0xFFFFFFFFu;

/** Identifies a texture registered with the renderer. */
using FTextureId = uint32;
inline constexpr FTextureId InvalidTextureId = 0xFFFFFFFFu;

/** The channel of a texture a single value is read from. */
enum class ETextureChannel : uint8
{
	Red,
	Green,
	Blue,
	Alpha,
};

/** How a material uses its alpha, which is BaseColor's times the base colour texture's. */
enum class EAlphaMode : uint8
{
	/** Alpha is ignored: the surface is solid. */
	Opaque,
	/** Solid where alpha is at least AlphaCutoff and absent elsewhere: leaves, fences, grates. */
	Cutout,
	/**
	 * Mixed with what is behind it, by alpha: glass, water, smoke. Drawn after everything else, the farthest mesh
	 * first, so meshes that pass through each other mix in one order only. It casts shadows where alpha is at least
	 * AlphaCutoff.
	 */
	Blend,
};

/**
 * Draws a mesh at the entity's world transform with a PBR material. The surface colour is BaseColor multiplied by
 * the base colour texture. Every texture is optional (an invalid id reads as white, and a missing normal map leaves
 * the surface as it is) and multiplies, or for normal maps bends, the value next to it; all use the same texture
 * coordinates, tiled by UVScale. Base colour and emissive textures are colours (sRGB); the others are data, read as
 * stored: normal maps in the OpenGL convention (green points up the texture, as Blender and glTF write them), and
 * metallic, roughness and occlusion maps from one channel each, red unless set otherwise. So one image can hold all
 * three: glTF and "ORM" or "ARM" textures have occlusion in red, roughness in green and metalness in blue.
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
	FTextureId NormalTextureId = InvalidTextureId;
	/** How strongly the normal map bends the surface: 0 flat, 1 as the map says. */
	float NormalScale = 1.0f;
	FTextureId MetallicTextureId = InvalidTextureId;
	ETextureChannel MetallicChannel = ETextureChannel::Red;
	FTextureId RoughnessTextureId = InvalidTextureId;
	ETextureChannel RoughnessChannel = ETextureChannel::Red;
	/** Darkens ambient and environment light, as screen space ambient occlusion does; never direct light. */
	FTextureId OcclusionTextureId = InvalidTextureId;
	ETextureChannel OcclusionChannel = ETextureChannel::Red;
	/** Light the surface gives off, unaffected by lighting: EmissiveColor * EmissiveIntensity * the texture. */
	glm::vec3 EmissiveColor{0.0f};
	float EmissiveIntensity = 1.0f;
	FTextureId EmissiveTextureId = InvalidTextureId;
	EAlphaMode AlphaMode = EAlphaMode::Opaque;
	float AlphaCutoff = 0.5f;
	/** Draws the back of the surface too, lit as a surface facing the other way. For leaves, cloth and paper. */
	bool bDoubleSided = false;
	/**
	 * How many metres away the mesh is still drawn, its shadow too. 0: at any distance. For small things that there are
	 * many of.
	 */
	float MaxDrawDistance = 0.0f;
	/**
	 * What the surface looks like, in place of the values and textures above, as a graph of nodes made in the editor's
	 * Material Editor says. Such a graph can ask for BaseColor (its Object Color node), and UVScale, the shadows and
	 * MaxDrawDistance count for it too.
	 */
	FMaterialId MaterialId = InvalidMaterialId;
	/** Four numbers of this mesh's own for the graph of its material (the Custom Data node). */
	glm::vec4 CustomData{0.0f};
};

/** Identifies a landscape in the landscape library (FLandscapeLibrary). */
using FLandscapeId = uint32;
inline constexpr FLandscapeId InvalidLandscapeId = 0xFFFFFFFFu;

/** What one kind of a landscape's ground looks like, such as its grass. */
struct FLandscapeLayer
{
	/** Linear; times the texture. */
	glm::vec3 Color{1.0f};
	FTextureId TextureId = InvalidTextureId;
	/** As FMeshRendererComponent's. */
	FTextureId NormalTextureId = InvalidTextureId;
	float Roughness = 0.9f;
	/** How many metres of ground its textures cover before they begin again. */
	float TextureSize = 4.0f;
};

/**
 * Ground with hills and valleys, whose middle is where its entity is. Its heights, and how much of each layer there is
 * where, are in a file of their own (FLandscape), which the editor's landscape tools change. With a collider of the
 * shape Mesh that names no mesh, it is solid; it cannot move then.
 */
struct FLandscapeComponent
{
	FLandscapeId LandscapeId = InvalidLandscapeId;
	/** Grass, rock, soil and sand, until they are given another look. */
	std::array<FLandscapeLayer, 4> Layers{
		FLandscapeLayer{glm::vec3(0.07f, 0.13f, 0.03f)},
		FLandscapeLayer{glm::vec3(0.15f, 0.14f, 0.13f)},
		FLandscapeLayer{glm::vec3(0.13f, 0.08f, 0.045f)},
		FLandscapeLayer{glm::vec3(0.45f, 0.37f, 0.24f)},
	};
	bool bCastShadows = true;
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
	/** The tightest shape without dents around a mesh, for any body: rocks, crates, tools. */
	ConvexHull,
	/**
	 * A mesh's own triangles, dents and holes included, for level geometry: static and kinematic bodies only (a
	 * dynamic one uses the convex hull instead). Like the surface that is drawn, it is solid from the front only, and
	 * hollow: bodies and rays that start inside pass out of it, and a trigger notices only what touches the surface.
	 */
	Mesh,
};

/** The collision layers mask with every layer in it. */
inline constexpr uint32 AllCollisionLayers = 0xFFFFFFFFu;

/**
 * Collision shape. By itself it is solid and stays where it is, as ground and walls do; with an FRigidBodyComponent
 * or an FCharacterComponent it moves. The entity's world scale at creation time is applied to the dimensions (changing
 * the scale later rebuilds the body).
 *
 * Below an entity with one of those, without an FRigidBodyComponent of its own, it is a part of that entity's body: a
 * table is a body whose top and legs are colliders on entities below it. Each part has its own friction and
 * restitution, but they have the layers of the body's entity's collider (of the first part, if that has none), and are
 * triggers if that is one. A character walks with its own collider only, and the others are there for what is thrown
 * at it. Two kinds have a body of their own instead, which goes along and does not touch the one
 * above: triggers, such as how far a guard sees, and what hangs on a bone (FBoneAttachmentComponent), such as the head
 * of a character that can be hit.
 */
struct FColliderComponent
{
	EColliderShape Shape = EColliderShape::Box;
	/**
	 * Box: half size on each axis. Sphere: x is the radius. Capsule: x is the radius and y the half height of the
	 * cylindrical part (the full height is 2 * y + 2 * x). ConvexHull and Mesh take their size from the mesh.
	 */
	glm::vec3 HalfExtents{0.5f};
	/** The mesh of the ConvexHull and Mesh shapes; when invalid, the one the entity's FMeshRendererComponent draws. */
	FMeshId MeshId = InvalidMeshId;
	/** Shape centre relative to the entity origin, in the entity's local space. */
	glm::vec3 Offset{0.0f};
	/** Triggers detect overlaps and report collision events but never push anything. */
	bool bIsTrigger = false;
	float Friction = 0.5f;
	float Restitution = 0.0f;
	/**
	 * The layers the collider is in, a bit for each of 32, whose meaning is the game's to choose. Raycasts and overlaps
	 * can ask for some layers only.
	 */
	uint32 Layers = 1;
	/**
	 * The layers it collides with. Two colliders collide, or notice each other as triggers, when each has a layer that
	 * the other collides with.
	 */
	uint32 CollidesWith = AllCollisionLayers;
	/**
	 * Characters that find their way (FNavMeshBoundsComponent) walk on it and around it, if it stays where it is. Turn
	 * it off for what does not stop them, such as an invisible wall that only holds the camera.
	 */
	bool bAffectsNavigation = true;
};

/**
 * A box in which characters can find their way, after Unreal's Nav Mesh Bounds Volume. The solid colliders in it that
 * stay where they are (IsStaticCollider) are looked at for ground to walk on, and what is found, the nav mesh, is what
 * AI controllers and INavigationSystem search for paths. It follows the colliders as they come, go and change.
 *
 * Several boxes make one nav mesh together, for characters of one size: those of the scene's first box.
 */
struct FNavMeshBoundsComponent
{
	/** The box's size along each axis, around the entity's origin and turned with it. */
	glm::vec3 Size{20.0f, 10.0f, 20.0f};
	/** How far the middle of a character stays away from walls and edges: the radius of its collider. */
	float AgentRadius = 0.35f;
	/** The least room it needs above the ground: the height of its collider. */
	float AgentHeight = 1.8f;
	/** The steepest slope it walks on, in degrees from 0 to 85 (FCharacterComponent::MaxSlope). */
	float MaxSlope = 50.0f;
	/** The highest step it takes, in metres (FCharacterComponent::StepHeight). */
	float StepHeight = 0.3f;
};

enum class EJointType : uint8
{
	/** Holds the body in place and orientation, as if glued. */
	Fixed,
	/** Holds the anchor in place, and lets the body turn around it in every direction: chains, pendulums, hips. */
	Ball,
	/** Lets the body turn around Axis through the anchor: doors, wheels, knees. */
	Hinge,
	/** Lets the body move along Axis without turning: drawers, lifts, pistons. */
	Slider,
	/** Holds the anchor at a distance from ConnectedAnchor: rods, and with limits ropes, and with a spring springs. */
	Distance,
};

/**
 * Joins a physics body to another one, or to the world. The body is the one of the joint's entity, or else of the
 * closest parent that has one: child entities give a body more joints than one.
 *
 * The bodies are joined as they are when the joint is first simulated. That is where a Hinge's angle and a Slider's
 * position are 0, and it stays so until the joint's type, anchors, axis or connected entity change.
 */
struct FJointComponent
{
	EJointType Type = EJointType::Fixed;
	/** The entity whose body (its own or its closest parent's) holds this one; null for the world. */
	FEntity Connected = NullEntity;
	/** Where the joint is, in the space of its entity. */
	glm::vec3 Anchor{0.0f};
	/** Hinge and Slider: the direction to turn around or move along, in the space of the joint's entity. */
	glm::vec3 Axis{0.0f, 1.0f, 0.0f};
	/** Distance: the other end, in the space of the connected entity, or of the world. */
	glm::vec3 ConnectedAnchor{0.0f};
	/**
	 * Keeps the joint's Position between LimitMin and LimitMax. A Hinge's are degrees from -180 to 0 and from 0 to 180,
	 * a Slider's metres up to 0 and from 0. A Distance joint's are metres; without limits it keeps its first distance.
	 */
	bool bLimits = false;
	float LimitMin = 0.0f;
	float LimitMax = 0.0f;
	/** Hinge and Slider: drives the joint at MotorSpeed. At speed 0 it is a brake. */
	bool bMotor = false;
	/** Degrees per second, counterclockwise around Axis, or metres per second along it. */
	float MotorSpeed = 0.0f;
	/** The most the motor can do, in newton metres (Hinge) or newtons (Slider). */
	float MotorForce = 1000.0f;
	/**
	 * Hinge, Slider and Distance: makes the limits (or the distance) springs that swing this many times a second. 0 is
	 * hard.
	 */
	float SpringFrequency = 0.0f;
	/** How fast the springs come to rest: 0 swings for long, 1 not at all. */
	float SpringDamping = 0.5f;
	/** Whether the two bodies collide with each other. */
	bool bCollideConnected = false;
	/** The joint breaks when more than so many newtons pull at it; 0 never does. */
	float BreakForce = 0.0f;
	/** The same for what twists it, in newton metres. Ball and Distance joints turn freely, and are never twisted. */
	float BreakTorque = 0.0f;
	/**
	 * It broke, and holds nothing. The simulation writes it; setting it back to false joins the bodies again, as they
	 * are then.
	 */
	bool bBroken = false;
	/** Where the joint is now: degrees (Hinge) or metres (Slider, Distance). The simulation writes it. */
	float Position = 0.0f;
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
	/** Prevents the body from rotating. For players and creatures see FCharacterComponent. */
	bool bLockRotation = false;
	/** Metres per second, world space. */
	glm::vec3 LinearVelocity{0.0f};
	/** Radians per second, world space. */
	glm::vec3 AngularVelocity{0.0f};
};

/**
 * Moves its entity through the scene the way players and creatures do, where a rigid body would slide, tip over and
 * bounce: it walks at the velocity asked for, up and down slopes and steps, slides along walls, stands still on slopes,
 * rides on what it stands on, falls and jumps. Up is +Y.
 *
 * Needs an FColliderComponent on the same entity, usually a Capsule, and takes the place of an FRigidBodyComponent. The
 * simulation writes the entity's position; its rotation stays gameplay's, to face where it likes. Assigning a position
 * teleports it. To others it is like a kinematic body: rays, overlaps, triggers and collision events notice it, and
 * dynamic bodies bounce off it without moving it. Kinematic bodies push it out of their way.
 */
struct FCharacterComponent
{
	/**
	 * The velocity to walk with, in metres per second in world space: along the ground and relative to it, so on a
	 * moving platform zero stands still on the platform. It stays until it is changed. Y counts only without gravity
	 * (GravityScale 0), where the character flies, for swimming and ladders.
	 */
	glm::vec3 Move{0.0f};
	/**
	 * The velocity it has, in metres per second in world space. The simulation writes it after every step, and
	 * assigning a different value applies it, as a jump (add to Y) or a knock. From there it returns to the one of
	 * Move.
	 */
	glm::vec3 Velocity{0.0f};
	/** How fast the velocity becomes Move's on the ground, in metres per second per second: low values are like ice. */
	float Acceleration = 50.0f;
	/** The same in the air: how much it can steer while it falls. */
	float AirAcceleration = 10.0f;
	/** The steepest slope it walks up and stands on, in degrees from 1 to 85. It slides down steeper ones. */
	float MaxSlope = 50.0f;
	/**
	 * The highest step it walks up, and walks down without falling, in metres. Round shapes, such as a Capsule, get
	 * over a little more.
	 */
	float StepHeight = 0.3f;
	float GravityScale = 1.0f;
	/** Kilograms: its weight on what it stands on, and how little impulses move it. */
	float Mass = 70.0f;
	/** The most force it pushes dynamic bodies with, in newtons. */
	float PushForce = 200.0f;
	/** Whether it stands on ground that is not too steep. The simulation writes it. */
	bool bOnGround = false;
	/** The entity it stands on, or null. The simulation writes it. */
	FEntity Ground = NullEntity;
};

/** Identifies a skeleton in the animation library (FAnimationLibrary). */
using FSkeletonId = uint32;
inline constexpr FSkeletonId InvalidSkeletonId = 0xFFFFFFFFu;

/** Identifies an animation in the animation library (FAnimationLibrary). */
using FAnimationId = uint32;
inline constexpr FAnimationId InvalidAnimationId = 0xFFFFFFFFu;

/** How the bones of a skeleton are at one moment. */
struct FSkeletonPose
{
	/** Null when there is no pose. */
	std::shared_ptr<const FSkeleton> Skeleton;
	/** For each bone of Skeleton, from its space to the model's, which is that of the entity that has the pose. */
	std::vector<glm::mat4> BoneToModel;

	/** The bone's matrix, or null when there is no such bone. */
	const glm::mat4* FindBone(std::string_view Name) const;
};

/** An animation that is being played, or fades out while the one after it fades in. */
struct FAnimationLayer
{
	FAnimationId AnimationId = InvalidAnimationId;
	float Position = 0.0f;
	/** 0 while it stands still. */
	float PlayRate = 1.0f;
	bool bLoop = true;
	/** How far it has faded in over those before it: 0 to 1. */
	float Weight = 1.0f;
};

/**
 * How an animation is played, by an FAnimationPlayerComponent or on an FAnimationLayerComponent.
 *
 * Game code changes these members, and FAnimationLibrary::Update does the rest once a frame. Another AnimationId plays
 * that animation from its beginning (or from Position, if that is set too), blending over from what played before.
 */
struct FAnimationPlayback
{
	/** Any animation that moves bones with the skeleton's names, whichever file it is from. */
	FAnimationId AnimationId = InvalidAnimationId;
	bool bPlaying = true;
	/** Starts again at the end, rather than staying in its last pose. */
	bool bLoop = true;
	/** 2 plays it twice as fast, and negative rates backwards. */
	float PlayRate = 1.0f;
	/** Seconds into the animation. Setting it jumps there. */
	float Position = 0.0f;
	/** Seconds it takes to blend over from the last animation to another. */
	float BlendTime = 0.2f;
	/** How long the animation is, in seconds. Written by the engine, as bFinished is. */
	float Duration = 0.0f;
	/** The animation has come to its end, which it only does without bLoop. */
	bool bFinished = false;

	/** Plays an animation from its beginning, blending over from what is playing, also when that is the same one. */
	void Play(FAnimationId InAnimationId, bool bInLoop = true);

	// ---- What the engine keeps (not reflected, so neither saved nor seen by scripts) ----

	/** What was played in the last update, with its weight; unset before the first one. */
	std::optional<FAnimationLayer> Current;
	/** The animations that fade out, the oldest first. */
	std::vector<FAnimationLayer> Previous;
	/** The animation's events that came in the last update (FAnimationClip::Events), for the game's code to hear of. */
	std::vector<std::string> Events;
	/** Play was called since the last update. */
	bool bRestart = false;
	/** It was put where it is, rather than played there, so events at that very time are still to come. */
	bool bJumped = true;
};

/**
 * Moves the bones of a skeleton: plays an animation on the meshes skinned to it, after Unreal's skeletal mesh
 * component. It is on the entity at the top of a model, and the meshes are on it or on entities below it, where those
 * that are skinned (FMeshData::IsSkinned) take the bones' pose from the closest player above them. Without an animation
 * the skeleton stands as its file has it.
 */
struct FAnimationPlayerComponent : FAnimationPlayback
{
	FSkeletonId SkeletonId = InvalidSkeletonId;

	/** Written by the engine, and neither saved nor seen by scripts. */
	FSkeletonPose Pose;
};

/**
 * Plays another animation over what the closest FAnimationPlayerComponent plays, on its entity or above it, on a part
 * of the skeleton: reloading with the arms while the legs run, as a slot with a layered blend does in Unreal. It fades
 * in when an animation begins, within BlendTime, and out again when one without bLoop has come to its end, or when it
 * has none (Stop). A player with several layers has them on several entities below it: the later ones in the Outliner
 * lie over those before.
 */
struct FAnimationLayerComponent : FAnimationPlayback
{
	/** It moves this bone and all that hang from it; all bones if empty. */
	std::string Bone;
	/** How much it counts when it has faded in: 0 to 1. */
	float Weight = 1.0f;
	/**
	 * Adds what its animation does, compared with its own first frame, to what the bones do anyway, rather than
	 * putting its pose in the place of theirs: breathing, a recoil, looking up and down.
	 */
	bool bAdditive = false;

	/** Plays an animation from its beginning, once by default, after which the layer fades out. */
	void Play(FAnimationId InAnimationId, bool bInLoop = false) { FAnimationPlayback::Play(InAnimationId, bInLoop); }
	/** Fades out. */
	void Stop() { AnimationId = InvalidAnimationId; }

	/** How far it has faded in: 0 to 1. Written by the engine. */
	float Fade = 0.0f;
};

/**
 * Attaches its entity to a bone, as Unreal's sockets do: a sword in a hand, a hat on a head. The bone is one of the
 * closest FAnimationPlayerComponent above the entity, and its Transform is then relative to the bone, instead of to its
 * parent. Where there is no such bone it has no effect.
 */
struct FBoneAttachmentComponent
{
	std::string Bone;
};

/** Where a particle system's particles begin, and which way they go. */
enum class EParticleShape : uint8
{
	/** On a disc of ShapeRadius across the entity's +Y axis, along that axis or up to ConeAngle away from it. */
	Cone,
	/** In a ball of ShapeRadius, away from its middle. */
	Sphere,
	/** In a box of ShapeSize, along the entity's +Y axis. */
	Box,
};

/** How particles mix with what is behind them. */
enum class EParticleBlend : uint8
{
	/** They hide it as much as their alpha says: smoke, dust, leaves. */
	Translucent,
	/** Their light is added to it, so that many of them are brighter than one: fire, sparks, magic. */
	Additive,
};

/** Which of the images in its texture a particle shows (FParticleSystemComponent::ImageColumns). */
enum class EParticleImages : uint8
{
	/** One of them, for all of its life. */
	Random,
	/** All of them, one after the other: an animation as long as its life. */
	OverLife,
};

/** What becomes of a particle that hits a collider. */
enum class EParticleCollision : uint8
{
	/** It goes through everything. */
	None,
	/** It bounces off, slides and comes to rest: sparks on the floor, shells, debris. */
	Bounce,
	/** It is gone: rain. */
	End,
};

/** One particle of an FParticleSystemComponent, in the world, or in the space of its entity with bLocalSpace. */
struct FParticle
{
	glm::vec3 Position{0.0f};
	/** Seconds since it began. */
	float Age = 0.0f;
	/** Metres per second. */
	glm::vec3 Velocity{0.0f};
	/** The age at which it ends. */
	float Lifetime = 1.0f;
	/** Metres, at the beginning. */
	float Size = 0.0f;
	/** Radians, counter-clockwise as the camera sees it. */
	float Rotation = 0.0f;
	/** Radians per second. */
	float RotationRate = 0.0f;
	/** Which of the images it shows, from 0 up to 1. */
	float Image = 0.0f;
	/** What it is turned around, for those that are meshes. */
	glm::vec3 Axis{0.0f, 1.0f, 0.0f};
	/** Where up is on the surface that it lies on or slides along; 0 in the air. */
	glm::vec3 Ground{0.0f};
};

/**
 * Makes particles, small pictures that face the camera and move and change through their short lives: fire, smoke,
 * sparks, rain. It is an emitter as Unreal's particle systems have several of; an effect of several is as many
 * entities, one below the other. Where two numbers are given for something, each particle gets one between them.
 *
 * Distances are metres and angles degrees. The entity's scale makes the shape larger, and particles faster and larger
 * with it. Particles that are pictures cast no shadows; those that are meshes do.
 *
 * Game code changes these members, and UpdateParticles (Core/Particles.h) does the rest once a frame, in games
 * FParticleUpdateSystem.
 */
struct FParticleSystemComponent
{
	/** Whether it makes particles. Those that it has made live on without. */
	bool bPlaying = true;
	/** Goes on after Duration, with another burst, rather than coming to its end. */
	bool bLoop = true;
	/** Seconds it makes particles for, or from one burst to the next. */
	float Duration = 2.0f;
	/** Begins as if it had played for that many seconds already, such as smoke that was there before the player. */
	float WarmupTime = 0.0f;
	/**
	 * In a game, destroys its entity with all below once it is finished and so are all particle systems below: for
	 * effects that a game puts into the scene and then forgets about.
	 */
	bool bDestroyWhenFinished = false;

	/** Particles per second. */
	float SpawnRate = 30.0f;
	/** Particles that it begins with, all at once, and again every Duration with bLoop. */
	int32 BurstCount = 0;
	/** While there are as many it makes no new ones. MaxParticlesPerSystem is the most. */
	int32 MaxParticles = 1000;
	/** Seconds. */
	glm::vec2 Lifetime{1.0f, 2.0f};

	EParticleShape Shape = EParticleShape::Cone;
	float ShapeRadius = 0.1f;
	/** From the middle of the cone to its edge: 0 is straight along +Y, 90 half of all directions and 180 all. */
	float ConeAngle = 15.0f;
	glm::vec3 ShapeSize{1.0f};
	/** At the beginning, in metres per second. Negative is the other way. */
	glm::vec2 Speed{1.0f, 2.0f};
	/** How velocity changes, in metres per second squared in the world: (0, -9.81, 0) falls, (0, 1, 0) rises. */
	glm::vec3 Acceleration{0.0f};
	/** How fast the air slows it down: velocity falls to 37% in 1 / Drag seconds. */
	float Drag = 0.0f;
	/** Particles move with the entity, as a flame does with its torch, rather than staying where they are. */
	bool bLocalSpace = false;

	/** Across, at the beginning, in metres. */
	glm::vec2 Size{0.1f, 0.2f};
	/** The size at the end, times that at the beginning. */
	float EndScale = 1.0f;
	/** The part of its life, from 0 to 1, in which it keeps its size before that changes. */
	float ScaleDelay = 0.0f;
	/** How far it is turned at the beginning, in degrees. */
	glm::vec2 Rotation{0.0f, 360.0f};
	/** Degrees per second. */
	glm::vec2 RotationRate{0.0f, 0.0f};
	/**
	 * Draws each particle as a streak along its way, longer by what it moves in this many seconds: 0.05 for sparks or
	 * rain. Rotation then means nothing.
	 */
	float Stretch = 0.0f;

	/** The colour at the beginning and at the end, times the texture's. Alpha is how much of it there is. */
	glm::vec4 StartColor{1.0f};
	glm::vec4 EndColor{1.0f, 1.0f, 1.0f, 0.0f};
	/** The part of its life, from 0 to 1, in which it fades in. */
	float FadeIn = 0.1f;
	/** Times the colours: above 1 for what glows. */
	float Intensity = 1.0f;
	EParticleBlend Blend = EParticleBlend::Translucent;
	/** The scene's lights shine on it, as on smoke or dust, rather than it being as bright everywhere. */
	bool bLit = false;
	/** Without one, particles are soft round dots. */
	FTextureId TextureId = InvalidTextureId;
	/** Into how many images of the same size the texture is cut, counted from the top left along the rows. */
	int32 ImageColumns = 1;
	int32 ImageRows = 1;
	EParticleImages Images = EParticleImages::Random;

	/**
	 * Particles are copies of this mesh rather than pictures, turned around a random axis: debris, shells, leaves. Size
	 * is then how many times as large as in its file they are. They are solid, lit and cast shadows, so Blend, bLit,
	 * Images, Stretch, FadeIn and the colours' alpha mean nothing to them: an EndScale of 0 with a ScaleDelay of 0.9
	 * lets them go quietly.
	 */
	FMeshId MeshId = InvalidMeshId;
	/** Of the mesh, from 0 to 1. */
	float Metallic = 0.0f;
	float Roughness = 0.8f;

	/** What becomes of those that hit a collider, in games. With bLocalSpace they go through everything. */
	EParticleCollision Collision = EParticleCollision::None;
	/** With how much of the speed at which it came it leaves a surface again, from 0 to 1. */
	float Bounce = 0.3f;
	/** How much surfaces slow down what slides along them: 0 is ice, 1 rubber. */
	float Friction = 0.5f;
	/** How far from its middle a particle touches things, times its size. */
	float CollisionRadius = 0.5f;
	/** It collides with what is in one of these layers (FColliderComponent::Layers). */
	uint32 CollisionLayers = AllCollisionLayers;

	/** Seconds: each particle draws the way that it has come in this time behind it, as a ribbon. 0 for none. */
	float TrailTime = 0.0f;
	/** How wide the ribbon is at the particle, times its size. It gets narrower and fainter from there. */
	float TrailWidth = 1.0f;

	/** Seconds since it began, up to Duration. Setting it to 0 begins anew. Written by the engine, as are the next. */
	float Time = 0.0f;
	/** How many particles there are. */
	int32 NumParticles = 0;
	/** It makes no more particles and the last one has gone, after it was stopped or, without bLoop, by itself. */
	bool bFinished = false;

	/** Begins anew, with a burst if it has one. The particles that it has made before live on. */
	void Play();
	/** Makes no more particles. Those that there are live on. */
	void Stop() { bPlaying = false; }

	// ---- What the engine keeps (not reflected, so neither saved nor seen by scripts) ----

	std::vector<FParticle> Particles;
	/** Where each has been, the newest first: NumParticleTrailPoints for each with a TrailTime, else none. */
	std::vector<glm::vec3> TrailPoints;
	/** TrailTime in the last update. */
	float PointsTrailTime = 0.0f;
	/** The part of the next particle that is due already, from 0 to 1. */
	float SpawnDebt = 0.0f;
	/** Where the entity was in the last update. */
	glm::vec3 LastPosition{0.0f};
	/** bLocalSpace in the last update: the space Particles are in. */
	bool bParticlesInLocalSpace = false;
	/** Of its random numbers; 0 before the first. */
	uint64 RandomState = 0;
};

/** The most particles one system has at once, whatever its MaxParticles. */
inline constexpr int32 MaxParticlesPerSystem = 100000;

/** How many places the trail of a particle goes through. */
inline constexpr int32 NumParticleTrailPoints = 13;

/** How the ribbon of a trail lies in the world. */
enum class ETrailFacing : uint8
{
	/** It turns to face the camera: smoke behind a rocket, light behind a bullet. */
	Camera,
	/** Its width is along the entity's Y axis, as if that had painted it: the way of a sword's blade. */
	Entity,
};

/** A place on the way of an entity with an FTrailComponent. */
struct FTrailPoint
{
	glm::vec3 Position{0.0f};
	/** The entity's Y axis there, as long as its scale. */
	glm::vec3 Side{0.0f, 1.0f, 0.0f};
	/** Seconds since the entity left it. */
	float Age = 0.0f;
	/** Metres along the way from where it began. */
	float Distance = 0.0f;
	/** A trail begins here, rather than that it goes on from the point before. */
	bool bBegins = false;
};

/**
 * Draws the way that its entity has come in the last seconds behind it, as a ribbon that fades: the swing of a sword,
 * the smoke of a rocket, the light of a bullet. Put it on an entity of its own at the place that it should come from,
 * below the one that moves: then, when that is destroyed, the trail can be left behind (FScene::SetParent, with
 * bEmitting off and bDestroyWhenFinished on).
 *
 * Game code changes these members, and UpdateTrails (Core/Trails.h) does the rest once a frame, in games
 * FParticleUpdateSystem.
 */
struct FTrailComponent
{
	/** Whether it goes on from where the entity is now. What there is stays for its Lifetime without. */
	bool bEmitting = true;
	/** Seconds that each piece of it stays. */
	float Lifetime = 0.5f;
	/** Across, where the entity is, in metres, times its scale. */
	float Width = 0.2f;
	/** The width at its end, times that at the entity. */
	float EndScale = 0.0f;
	ETrailFacing Facing = ETrailFacing::Camera;
	/** It gets a point whenever the entity has moved as far, in metres. */
	float MinDistance = 0.05f;

	/** The colour at the entity and at the end, times the texture's. Alpha is how much of it there is. */
	glm::vec4 StartColor{1.0f};
	glm::vec4 EndColor{1.0f, 1.0f, 1.0f, 0.0f};
	/** Times the colours: above 1 for what glows. */
	float Intensity = 1.0f;
	EParticleBlend Blend = EParticleBlend::Translucent;
	/** The scene's lights shine on it. */
	bool bLit = false;
	/** Its top is at the entity and its bottom at the end. Without one, the trail is soft at its edges. */
	FTextureId TextureId = InvalidTextureId;
	/** The texture is repeated each time after so many metres; 0 stretches it over all of the trail. */
	float TextureLength = 0.0f;
	/** In a game, destroys its entity with all below once it is not bEmitting and the last piece of it has gone. */
	bool bDestroyWhenFinished = false;

	/** Takes the trail away. It begins anew from where the entity is next: for one that is put somewhere else. */
	void Clear()
	{
		Points.clear();
		bFollows = false;
	}

	// ---- What the engine keeps (not reflected, so neither saved nor seen by scripts) ----

	/** The oldest first. The last one is where the entity is while bFollows. */
	std::vector<FTrailPoint> Points;
	bool bFollows = false;
};

/** Identifies a sound loaded into the audio engine. Ids are never reused, so a stale id stays invalid. */
using FSoundId = uint32;
inline constexpr FSoundId InvalidSoundId = 0xFFFFFFFFu;

/** How a spatial sound gets quieter with distance from the listener, between MinDistance and MaxDistance. */
enum class EAudioAttenuation : uint8
{
	/** Constant volume at any distance. */
	None,
	/** Physically based 1/distance falloff (the default). */
	Inverse,
	/** Straight line from full volume at MinDistance to silence at MaxDistance. */
	Linear,
	/** Steeper than inverse: (distance / MinDistance) ^ -Rolloff. */
	Exponential,
};

/** What a sound is for, so that players can make each kind louder or quieter (IAudioEngine::SetGroupVolume). */
enum class ESoundGroup : uint8
{
	/** What happens in the world. */
	Effects,
	Music,
	/** What characters say. */
	Voice,
	/** Buttons and messages. */
	Interface,
};

inline constexpr size_t NumSoundGroups = 4;

/**
 * Plays a sound from the entity. Spatial sounds are panned and attenuated by the entity's world position relative
 * to the listener; non-spatial sounds (music, UI) play exactly as authored. Start, stop and pause playback through
 * FAudioEngine; every setting here may be changed while the sound plays and takes effect on the next update.
 */
struct FAudioSourceComponent
{
	FSoundId SoundId = InvalidSoundId;
	/** Whose volume it has besides its own. */
	ESoundGroup Group = ESoundGroup::Effects;
	/** Linear gain, 1 = as authored. */
	float Volume = 1.0f;
	/** Playback rate multiplier: 2 plays an octave higher and twice as fast. Must be greater than zero. */
	float Pitch = 1.0f;
	bool bLoop = false;
	/** Starts playing the first time the audio engine sees this component. */
	bool bPlayOnStart = true;
	/** Plays on while the game is paused, as a menu's music does, rather than waiting for the game to play on. */
	bool bPlayWhenPaused = false;
	bool bSpatial = true;
	EAudioAttenuation Attenuation = EAudioAttenuation::Inverse;
	/** Distance in metres up to which the sound plays at full volume. */
	float MinDistance = 1.0f;
	/** Distance in metres beyond which the sound gets no quieter. */
	float MaxDistance = 100.0f;
	/** Strength of the distance falloff; 1 is physically based for Inverse. */
	float Rolloff = 1.0f;
	/** The room around the listener (FReverbZoneComponent) answers it, if it is spatial. */
	bool bReverb = true;
};

/**
 * A box in which spatial sounds echo, after the reverb of Unreal's Audio Volume: a cave, a hall, a bathroom. What
 * counts is where the listener is. Where boxes overlap, the smaller one is heard, as a room inside a cave.
 */
struct FReverbZoneComponent
{
	/** The box's size along each axis, around the entity's origin and turned with it. */
	glm::vec3 Size{10.0f, 5.0f, 10.0f};
	/** How loud the echoes are next to the sounds themselves; 1 is about as loud. */
	float Volume = 0.5f;
	/** Seconds until an echo is gone (60 dB quieter): 0.5 for a room, 2 for a hall, 6 for a cathedral. */
	float DecayTime = 1.5f;
	/** How much faster high tones fade, from 0 (tiles, bare stone) to 1 (curtains, snow). */
	float Damping = 0.5f;
	/** Metres outside the box over which it fades away. */
	float BlendDistance = 2.0f;
};

/**
 * Marks the entity whose ears hear spatial sounds: its world position, its -Z forward and +Y up axes. Only one
 * listener is used (which one is unspecified if several exist). Without any, the camera the scene is seen through
 * (FScene::FindViewCamera) is the listener, and failing that the world origin looking down -Z.
 */
struct FAudioListenerComponent
{
};

/** What a widget is laid out on. */
enum class EWidgetSpace : uint8
{
	/** The rectangle of the closest widget above it, or the whole screen. */
	Screen,
	/**
	 * The point of the screen where its entity is in the world, as a name over a character. It is as large there as
	 * anywhere else on the screen, however far away that is.
	 */
	World,
};

/**
 * A rectangle of the game's user interface over the scene, as a slot of Unreal's canvas panel: laid out against the
 * rectangle of the closest entity above it with a Widget, or the whole screen. What it shows is its Image, over that
 * the filled part of its ProgressBar and over both its TextBlock, and its children's widgets come after it, over it.
 * Its transform is not used, except in the world (EWidgetSpace::World): then the entity's place takes the place of
 * the rectangle above it, as one without any size, so that only Position and Alignment say where it is from there.
 *
 * Units are pixels of a screen whose shortest side has 1080 of them: on other screens everything is scaled by the
 * shortest side / 1080, as Unreal's default DPI scaling does, so the interface looks the same on every window. Y points
 * down, from the top left.
 */
struct FWidgetComponent
{
	/**
	 * Where in the parent's rectangle it hangs from: 0 to 1, from the top left. With AnchorMin equal to AnchorMax it
	 * keeps its size; where they differ it stretches with the parent between them, Size added to that span.
	 */
	glm::vec2 AnchorMin{0.0f};
	glm::vec2 AnchorMax{0.0f};
	/** Where its Alignment point is, from the point between the anchors that Alignment picks. */
	glm::vec2 Position{0.0f};
	glm::vec2 Size{200.0f, 50.0f};
	/** The point of the rectangle that Position places: 0, 0 is its top left, 1, 1 its bottom right. */
	glm::vec2 Alignment{0.0f};
	/** Hidden widgets show nothing, and nor do the widgets below them. */
	bool bVisible = true;

	EWidgetSpace Space = EWidgetSpace::Screen;
	/**
	 * In the world, surfaces nearer to the camera than its entity hide it and the widgets below it, so keep the entity
	 * out of meshes: above a character's head. Without this it shows through walls. Blended surfaces hide nothing.
	 */
	bool bHideBehindObjects = true;
	/** In the world, it is not shown when its entity is farther from the camera than this, in metres; 0 is no limit. */
	float MaxDrawDistance = 0.0f;
};

/** Identifies a font loaded by the renderer. */
using FFontId = uint32;
inline constexpr FFontId InvalidFontId = 0xFFFFFFFFu;

/** How the lines of a text sit in the width of its widget. */
enum class ETextJustify : uint8
{
	Left,
	Center,
	Right,
};

/** Where something sits in the height of its widget. */
enum class EVerticalAlignment : uint8
{
	Top,
	Center,
	Bottom,
};

/** Text in the entity's widget (FWidgetComponent), after Unreal's TextBlock. Lines break at "\n". */
struct FTextBlockComponent
{
	std::string Text;
	/** A TrueType or OpenType font; none is the engine's, Roboto. */
	FFontId FontId = InvalidFontId;
	/** The em size, in widget units. */
	float FontSize = 24.0f;
	/** Authored for display, as UI colours are; alpha fades the text. */
	glm::vec4 Color{1.0f};
	ETextJustify Justification = ETextJustify::Left;
	EVerticalAlignment VerticalAlignment = EVerticalAlignment::Top;
	/** Breaks lines between words to keep them within the widget's width. */
	bool bAutoWrapText = false;
};

/** An image filling the entity's widget (FWidgetComponent), after Unreal's Image; without a texture, a rectangle. */
struct FImageComponent
{
	FTextureId TextureId = InvalidTextureId;
	/** Multiplies the texture. Authored for display, as UI colours are; alpha fades it. */
	glm::vec4 Color{1.0f};
};

/** Which way a progress bar fills as its Percent grows. */
enum class EProgressBarFillType : uint8
{
	LeftToRight,
	RightToLeft,
	TopToBottom,
	BottomToTop,
	/** From the middle to all sides. */
	FillFromCenter,
	/** From the middle to the left and the right. */
	FillFromCenterHorizontal,
	/** From the middle up and down. */
	FillFromCenterVertical,
};

/**
 * A bar in the entity's widget (FWidgetComponent) that shows how much of something there is, such as health or what has
 * loaded, after Unreal's ProgressBar. This is its filled part; what it fills is the entity's Image, behind it.
 */
struct FProgressBarComponent
{
	/** How much is filled: 0 to 1, and no more or less than that is drawn for other values. */
	float Percent = 0.0f;
	EProgressBarFillType BarFillType = EProgressBarFillType::LeftToRight;
	/** Covers the whole bar, and shows where it is filled; none is plain colour. */
	FTextureId FillTextureId = InvalidTextureId;
	/** Multiplies the texture. Authored for display, as UI colours are; alpha fades it. */
	glm::vec4 FillColor{0.0f, 0.5f, 1.0f, 1.0f};
	/** Space between the widget's sides and the bar, in widget units: what shows of the Image around a full bar. */
	glm::vec2 BorderPadding{0.0f};
	/** For loading scenes: Percent is how much is there of the scene that the game is opening, while it plays. */
	bool bShowsLoading = false;
};

/** What the player does to a button. */
enum class EButtonState : uint8
{
	Normal,
	/** The cursor is on it, or it is the one chosen with a gamepad or the keys. */
	Hovered,
	/** The left mouse button holds it down, with the cursor on it, or the button or key that presses the chosen one. */
	Pressed,
};

/**
 * Makes the entity's widget (FWidgetComponent) a button, after Unreal's, with the widgets below it, such as its text.
 * The game's code hears of clicks: C++ from the actor's OnClicked, C# in OnButtonClicked of the scripts on it or above
 * it. Its Image shows what the player does to it: these colours take the place of the Image's own, which is the one it
 * has when nothing happens.
 *
 * The mouse reaches every button. For a gamepad and the arrow keys, a menu has one with bDefaultFocus.
 */
struct FButtonComponent
{
	/** Otherwise nothing happens to it. */
	bool bEnabled = true;
	glm::vec4 HoveredColor{0.85f, 0.85f, 0.85f, 1.0f};
	glm::vec4 PressedColor{0.65f, 0.65f, 0.65f, 1.0f};
	glm::vec4 DisabledColor{1.0f, 1.0f, 1.0f, 0.4f};
	/**
	 * While it is on the screen, its buttons can be chosen without a mouse, beginning with this one: a gamepad's
	 * directional pad or left stick and the arrow keys go to the next in their direction, and its bottom face button,
	 * Enter and Space press it. The game's code has none of these then (FWidgetInput). Without such a button on the
	 * screen they are all the game's.
	 */
	bool bDefaultFocus = false;
	/** Kept up to date while the game plays (FWidgetInput). */
	EButtonState State = EButtonState::Normal;
};

/** A saved value for one public field (or settable property) of a C# script, or one UPROPERTY of a C++ class. */
struct FScriptField
{
	/** The member's name, e.g. "Speed". */
	std::string Name;
	FDynamicValue Value;

	bool operator==(const FScriptField&) const = default;
};

/** One C# script on an entity, or one C++ class: the class to run and saved values for its fields. */
struct FScriptEntry
{
	/**
	 * Full name of the script class, e.g. "MyGame.PlayerController", or a C++ class without its prefix, e.g. "Door"
	 * for ADoor. An empty name runs nothing.
	 */
	std::string ClassName;
	/**
	 * Values for the script's public fields, copied into each new instance before OnStart. Fields not listed keep
	 * the value the class gives them; a value whose field is missing or has another type is skipped with a warning.
	 * Changing them does not affect an instance that already exists. FScriptHost::DescribeScript lists the fields.
	 */
	std::vector<FScriptField> Fields;

	bool operator==(const FScriptEntry&) const = default;
};

template <>
struct TPropertyTypeOf<std::vector<FScriptEntry>>
{
	static constexpr EPropertyType Value = EPropertyType::Scripts;
};

/**
 * Attaches C# scripts to the entity: for each entry the script host creates an instance of the named class (which
 * derives from PolygonPounder.Script) that receives the entity's lifecycle events. Instances follow the list: an
 * entry added gets a new instance, a removed one loses its instance, and the others keep theirs (instances are
 * matched to entries by class, in order).
 */
struct FScriptComponent
{
	/** The entity's scripts, in the order they receive events. A class may appear more than once. */
	std::vector<FScriptEntry> Scripts;
};

/**
 * What an entity is to C++ gameplay code: the class of its actor (deriving from AActor) and the components added to it
 * (deriving from UActorComponent), in any order. While the scene plays, its UWorld makes an object of each. Without an
 * actor class the components get a plain AActor. A second actor class is ignored with a warning: an entity is one
 * actor.
 */
struct FActorClassComponent
{
	/** The classes by their names without A or U, with values for their editable properties. */
	std::vector<FScriptEntry> Classes;
};

/**
 * What a scene has other than the rest of the project while it plays, after Unreal's World Settings: a menu and a level
 * differ in more than what is in them. The first in the scene counts, on whichever entity it is.
 */
struct FWorldSettingsComponent
{
	/** GameMode for a scene that plays without a game mode, so without a player: a menu. */
	static constexpr const char* NoGameMode = "None";

	/**
	 * The C++ class of the scene's rules (deriving from AGameModeBase, without its A), in place of the project's
	 * (Project.json's GameMode); empty for the project's.
	 */
	std::string GameMode;
};

/**
 * Another scene of the project that is part of this one while it is near, after Unreal's level streaming: a world that
 * is too large to be there as a whole is made of several. While the game plays, the scene's entities come below this
 * one once the camera is nearer than LoadDistance, without the game waiting for its files, and go when it is a fifth
 * farther away. They come as they are in the file each time; what the game has moved out of there stays.
 */
struct FLevelStreamingComponent
{
	/** Its path in the project, such as "Scenes/Village.scene.json". */
	std::string Scene;
	/** From the camera to this entity, in metres. 0 for a scene that only bShouldBeLoaded loads. */
	float LoadDistance = 100.0f;
	/** It is there at any distance. Set in the editor, it is there from the start; the game's code can set it too. */
	bool bShouldBeLoaded = false;
	/** Its entities are there; the engine's to write. */
	bool bLoaded = false;
};

/** Parent/child links. Managed exclusively through FScene to keep both directions consistent. */
struct FHierarchyComponent
{
	FEntity Parent = NullEntity;
	std::vector<FEntity> Children;
};
