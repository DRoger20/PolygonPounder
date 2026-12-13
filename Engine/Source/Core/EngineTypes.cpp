#include "Core/EngineTypes.h"

#include "Core/Components.h"

void RegisterEngineTypes(FTypeRegistry& Types)
{
	Types.RegisterEnum<EBodyType>("BodyType",
								  {
									  {"Static", EBodyType::Static},
									  {"Kinematic", EBodyType::Kinematic},
									  {"Dynamic", EBodyType::Dynamic},
								  });
	Types.RegisterEnum<EColliderShape>("ColliderShape",
									   {
										   {"Box", EColliderShape::Box},
										   {"Sphere", EColliderShape::Sphere},
										   {"Capsule", EColliderShape::Capsule},
										   {"ConvexHull", EColliderShape::ConvexHull},
										   {"Mesh", EColliderShape::Mesh},
									   });
	Types.RegisterEnum<EAudioAttenuation>("AudioAttenuation",
										  {
											  {"None", EAudioAttenuation::None},
											  {"Inverse", EAudioAttenuation::Inverse},
											  {"Linear", EAudioAttenuation::Linear},
											  {"Exponential", EAudioAttenuation::Exponential},
										  });

	Types.RegisterEnum<ETextureChannel>("TextureChannel",
										{
											{"Red", ETextureChannel::Red},
											{"Green", ETextureChannel::Green},
											{"Blue", ETextureChannel::Blue},
											{"Alpha", ETextureChannel::Alpha},
										});

	Types.RegisterEnum<EAlphaMode>("AlphaMode",
								   {
									   {"Opaque", EAlphaMode::Opaque},
									   {"Cutout", EAlphaMode::Cutout},
									   {"Blend", EAlphaMode::Blend},
								   });

	Types.RegisterComponent<FTransformComponent>("Transform", "Position, rotation and scale relative to the parent")
		.Property<&FTransformComponent::Position>("Position", "Metres")
		.Property<&FTransformComponent::Rotation>("Rotation", "Unit quaternion")
		.Property<&FTransformComponent::Scale>("Scale");

	Types.RegisterComponent<FCameraComponent>("Camera", "Perspective camera looking down its local -Z axis")
		.Property<&FCameraComponent::FovYDegrees>("FovYDegrees", "Vertical field of view")
		.Property<&FCameraComponent::NearPlane>("NearPlane", "Metres")
		.Property<&FCameraComponent::FarPlane>("FarPlane", "Metres")
		.Property<&FCameraComponent::ClearColor>(
			"ClearColor", "Background when no environment draws one", EPropertyFlags::Color);

	Types
		.RegisterComponent<FDirectionalLightComponent>("DirectionalLight",
													   "Infinitely distant light shining along local -Z")
		.Property<&FDirectionalLightComponent::Color>("Color", "Linear colour", EPropertyFlags::Color)
		.Property<&FDirectionalLightComponent::Intensity>("Intensity")
		.Property<&FDirectionalLightComponent::bCastShadows>("CastShadows")
		.Property<&FDirectionalLightComponent::SourceAngleDegrees>(
			"SourceAngleDegrees", "Angular diameter of the source; larger gives softer shadows")
		.Property<&FDirectionalLightComponent::ShadowBias>("ShadowBias", "Metres along the light direction");

	Types.RegisterComponent<FEnvironmentComponent>("Environment", "Image based lighting and sky from an HDR map")
		.AssetProperty<&FEnvironmentComponent::EnvironmentId>("Map", EAssetType::Environment, "HDR panorama")
		.Property<&FEnvironmentComponent::Intensity>("Intensity")
		.Property<&FEnvironmentComponent::bDrawBackground>("DrawBackground");

	Types.RegisterComponent<FMeshRendererComponent>("MeshRenderer", "Draws a mesh at the entity's transform")
		.AssetProperty<&FMeshRendererComponent::MeshId>("Mesh", EAssetType::Mesh)
		.Property<&FMeshRendererComponent::BaseColor>("BaseColor", "Multiplies the texture", EPropertyFlags::Color)
		.AssetProperty<&FMeshRendererComponent::TextureId>("Texture", EAssetType::Texture, "Base colour texture")
		.Property<&FMeshRendererComponent::UVScale>("UVScale", "Texture tiling")
		.Property<&FMeshRendererComponent::Metallic>("Metallic", "0 dielectric, 1 metal")
		.Property<&FMeshRendererComponent::Roughness>("Roughness", "0 mirror smooth, 1 fully rough")
		.Property<&FMeshRendererComponent::bCastShadows>("CastShadows")
		.Property<&FMeshRendererComponent::bReceiveShadows>("ReceiveShadows")
		.AssetProperty<&FMeshRendererComponent::NormalTextureId>(
			"NormalTexture", EAssetType::Texture, "Normal map (OpenGL convention: green up)")
		.Property<&FMeshRendererComponent::NormalScale>("NormalScale", "Normal map strength, 0 flat")
		.AssetProperty<&FMeshRendererComponent::MetallicTextureId>(
			"MetallicTexture", EAssetType::Texture, "Multiplies Metallic")
		.Property<&FMeshRendererComponent::MetallicChannel>("MetallicChannel", "Blue in glTF and ORM textures")
		.AssetProperty<&FMeshRendererComponent::RoughnessTextureId>(
			"RoughnessTexture", EAssetType::Texture, "Multiplies Roughness")
		.Property<&FMeshRendererComponent::RoughnessChannel>("RoughnessChannel", "Green in glTF and ORM textures")
		.AssetProperty<&FMeshRendererComponent::OcclusionTextureId>(
			"OcclusionTexture", EAssetType::Texture, "Ambient occlusion")
		.Property<&FMeshRendererComponent::OcclusionChannel>("OcclusionChannel", "Red in glTF and ORM textures")
		.Property<&FMeshRendererComponent::EmissiveColor>(
			"EmissiveColor", "Light given off; black for none", EPropertyFlags::Color)
		.Property<&FMeshRendererComponent::EmissiveIntensity>("EmissiveIntensity", "Multiplies EmissiveColor")
		.AssetProperty<&FMeshRendererComponent::EmissiveTextureId>(
			"EmissiveTexture", EAssetType::Texture, "Multiplies the emissive colour")
		.Property<&FMeshRendererComponent::AlphaMode>(
			"AlphaMode", "Opaque, Cutout (holes where alpha is below AlphaCutoff) or Blend (see-through)")
		.Property<&FMeshRendererComponent::AlphaCutoff>("AlphaCutoff", "The alpha a Cutout surface starts at")
		.Property<&FMeshRendererComponent::bDoubleSided>("DoubleSided", "Draws the back of the surface too");

	Types.RegisterComponent<FColliderComponent>("Collider", "Collision shape; needs a RigidBody to simulate")
		.Property<&FColliderComponent::Shape>(
			"Shape", "ConvexHull wraps a mesh; Mesh uses its triangles, for static and kinematic bodies")
		.Property<&FColliderComponent::HalfExtents>(
			"HalfExtents", "Box: half size. Sphere: x is the radius. Capsule: x radius, y half height")
		.AssetProperty<&FColliderComponent::MeshId>(
			"Mesh", EAssetType::Mesh, "For ConvexHull and Mesh; none means the MeshRenderer's")
		.Property<&FColliderComponent::Offset>("Offset", "Shape centre in local space")
		.Property<&FColliderComponent::bIsTrigger>("IsTrigger", "Reports overlaps without pushing")
		.Property<&FColliderComponent::Friction>("Friction")
		.Property<&FColliderComponent::Restitution>("Restitution", "Bounciness, 0 to 1")
		.Property<&FColliderComponent::Layers>(
			"Layers",
			"The layers it is in: 1 is layer 0, 2 is layer 1, 4 is layer 2, their sum several",
			EPropertyFlags::Bits)
		.Property<&FColliderComponent::CollidesWith>(
			"CollidesWith", "The layers it collides with; both colliders have to agree", EPropertyFlags::Bits);

	Types.RegisterComponent<FRigidBodyComponent>("RigidBody", "Physics body; needs a Collider")
		.Property<&FRigidBodyComponent::Type>("Type")
		.Property<&FRigidBodyComponent::Mass>("Mass", "Kilograms, dynamic bodies only")
		.Property<&FRigidBodyComponent::LinearDamping>("LinearDamping")
		.Property<&FRigidBodyComponent::AngularDamping>("AngularDamping")
		.Property<&FRigidBodyComponent::GravityScale>("GravityScale")
		.Property<&FRigidBodyComponent::bLockRotation>("LockRotation", "Prevents rotation, for characters")
		.Property<&FRigidBodyComponent::LinearVelocity>("LinearVelocity", "Metres per second, world space")
		.Property<&FRigidBodyComponent::AngularVelocity>("AngularVelocity", "Radians per second, world space");

	Types.RegisterComponent<FAudioSourceComponent>("AudioSource", "Plays a sound from the entity")
		.AssetProperty<&FAudioSourceComponent::SoundId>("Sound", EAssetType::Sound)
		.Property<&FAudioSourceComponent::Volume>("Volume", "Linear gain")
		.Property<&FAudioSourceComponent::Pitch>("Pitch", "Playback rate multiplier")
		.Property<&FAudioSourceComponent::bLoop>("Loop")
		.Property<&FAudioSourceComponent::bPlayOnStart>("PlayOnStart")
		.Property<&FAudioSourceComponent::bSpatial>("Spatial", "Panned and attenuated by position")
		.Property<&FAudioSourceComponent::Attenuation>("Attenuation")
		.Property<&FAudioSourceComponent::MinDistance>("MinDistance", "Metres of full volume")
		.Property<&FAudioSourceComponent::MaxDistance>("MaxDistance", "Metres beyond which it gets no quieter")
		.Property<&FAudioSourceComponent::Rolloff>("Rolloff", "Strength of the distance falloff");

	Types.RegisterComponent<FAudioListenerComponent>("AudioListener", "The ears that hear spatial sounds");

	Types.RegisterComponent<FScriptComponent>("Script", "Runs C# script classes on the entity")
		.Property<&FScriptComponent::Scripts>(
			"Scripts", "The scripts to run, each a class deriving from PolygonPounder.Script and its field values");
}
