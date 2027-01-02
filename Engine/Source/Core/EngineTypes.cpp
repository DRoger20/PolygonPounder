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
	Types.RegisterEnum<EJointType>("JointType",
								   {
									   {"Fixed", EJointType::Fixed},
									   {"Ball", EJointType::Ball},
									   {"Hinge", EJointType::Hinge},
									   {"Slider", EJointType::Slider},
									   {"Distance", EJointType::Distance},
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

	Types.RegisterEnum<ESoundGroup>("SoundGroup",
									{
										{"Effects", ESoundGroup::Effects},
										{"Music", ESoundGroup::Music},
										{"Voice", ESoundGroup::Voice},
										{"Interface", ESoundGroup::Interface},
									});

	Types.RegisterEnum<ETextureChannel>("TextureChannel",
										{
											{"Red", ETextureChannel::Red},
											{"Green", ETextureChannel::Green},
											{"Blue", ETextureChannel::Blue},
											{"Alpha", ETextureChannel::Alpha},
										});

	Types.RegisterEnum<EParticleShape>(
		"ParticleShape",
		{{"Cone", EParticleShape::Cone}, {"Sphere", EParticleShape::Sphere}, {"Box", EParticleShape::Box}});
	Types.RegisterEnum<EParticleBlend>(
		"ParticleBlend", {{"Translucent", EParticleBlend::Translucent}, {"Additive", EParticleBlend::Additive}});
	Types.RegisterEnum<EParticleImages>("ParticleImages",
										{{"Random", EParticleImages::Random}, {"OverLife", EParticleImages::OverLife}});
	Types.RegisterEnum<EParticleCollision>(
		"ParticleCollision",
		{{"None", EParticleCollision::None}, {"Bounce", EParticleCollision::Bounce}, {"End", EParticleCollision::End}});
	Types.RegisterEnum<ETrailFacing>("TrailFacing",
									 {{"Camera", ETrailFacing::Camera}, {"Entity", ETrailFacing::Entity}});

	Types.RegisterEnum<ETextJustify>("TextJustify",
									 {
										 {"Left", ETextJustify::Left},
										 {"Center", ETextJustify::Center},
										 {"Right", ETextJustify::Right},
									 });
	Types.RegisterEnum<EVerticalAlignment>("VerticalAlignment",
										   {
											   {"Top", EVerticalAlignment::Top},
											   {"Center", EVerticalAlignment::Center},
											   {"Bottom", EVerticalAlignment::Bottom},
										   });

	Types.RegisterEnum<EWidgetSpace>("WidgetSpace", {{"Screen", EWidgetSpace::Screen}, {"World", EWidgetSpace::World}});

	Types.RegisterEnum<EProgressBarFillType>(
		"ProgressBarFillType",
		{
			{"LeftToRight", EProgressBarFillType::LeftToRight},
			{"RightToLeft", EProgressBarFillType::RightToLeft},
			{"TopToBottom", EProgressBarFillType::TopToBottom},
			{"BottomToTop", EProgressBarFillType::BottomToTop},
			{"FillFromCenter", EProgressBarFillType::FillFromCenter},
			{"FillFromCenterHorizontal", EProgressBarFillType::FillFromCenterHorizontal},
			{"FillFromCenterVertical", EProgressBarFillType::FillFromCenterVertical},
		});

	Types.RegisterEnum<EButtonState>("ButtonState",
									 {
										 {"Normal", EButtonState::Normal},
										 {"Hovered", EButtonState::Hovered},
										 {"Pressed", EButtonState::Pressed},
									 });

	Types.RegisterEnum<EAlphaMode>("AlphaMode",
								   {
									   {"Opaque", EAlphaMode::Opaque},
									   {"Cutout", EAlphaMode::Cutout},
									   {"Blend", EAlphaMode::Blend},
								   });

	Types.RegisterComponent<FTransformComponent>("Transform", "Position, rotation and scale relative to the parent")
		.Property<&FTransformComponent::Position>("Position", "Metres")
		.Property<&FTransformComponent::Rotation>(
			"Rotation", "Unit quaternion; the editor shows it as pitch, yaw and roll, around X, Y and Z")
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
		.Property<&FDirectionalLightComponent::ShadowBias>("ShadowBias", "Metres along the light direction")
		.Property<&FDirectionalLightComponent::ShadowDistance>(
			"ShadowDistance", "Metres in front of the camera where shadows end; shorter makes them sharper");

	Types.RegisterComponent<FPointLightComponent>("PointLight", "Light that shines all around from where the entity is")
		.Property<&FPointLightComponent::Color>("Color", "Linear colour", EPropertyFlags::Color)
		.Property<&FPointLightComponent::Intensity>(
			"Intensity", "How bright it is at 1 metre, as a directional light's; a fourth of that at 2 metres")
		.Property<&FPointLightComponent::AttenuationRadius>("AttenuationRadius", "Metres to where no light is left")
		.Property<&FPointLightComponent::SourceRadius>("SourceRadius",
													   "Metres; the size of what shines: larger gives softer shadows")
		.Property<&FPointLightComponent::bCastShadows>("CastShadows")
		.Property<&FPointLightComponent::ShadowBias>("ShadowBias", "Metres");

	Types.RegisterComponent<FSpotLightComponent>("SpotLight", "Light that shines in a cone along local -Z")
		.Property<&FSpotLightComponent::Color>("Color", "Linear colour", EPropertyFlags::Color)
		.Property<&FSpotLightComponent::Intensity>(
			"Intensity", "How bright it is at 1 metre, as a directional light's; a fourth of that at 2 metres")
		.Property<&FSpotLightComponent::AttenuationRadius>("AttenuationRadius", "Metres to where no light is left")
		.Property<&FSpotLightComponent::InnerConeAngle>("InnerConeAngle",
														"Degrees from the cone's middle that get all of the light")
		.Property<&FSpotLightComponent::OuterConeAngle>("OuterConeAngle",
														"Degrees from the cone's middle to its edge, up to 80")
		.Property<&FSpotLightComponent::SourceRadius>("SourceRadius",
													  "Metres; the size of what shines: larger gives softer shadows")
		.Property<&FSpotLightComponent::bCastShadows>("CastShadows")
		.Property<&FSpotLightComponent::ShadowBias>("ShadowBias", "Metres");

	Types.RegisterComponent<FEnvironmentComponent>("Environment", "Image based lighting and sky from an HDR map")
		.AssetProperty<&FEnvironmentComponent::EnvironmentId>("Map", EAssetType::Environment, "HDR panorama")
		.Property<&FEnvironmentComponent::Intensity>("Intensity")
		.Property<&FEnvironmentComponent::bDrawBackground>("DrawBackground");

	Types.RegisterComponent<FFogComponent>("Fog", "Fog over the whole scene, densest at the entity's height and below")
		.Property<&FFogComponent::Color>("Color", "Its colour, as bright as it is", EPropertyFlags::Color)
		.Property<&FFogComponent::Density>("Density", "How much a metre hides, at the entity's height: 0.01 is thick")
		.Property<&FFogComponent::HeightFalloff>("HeightFalloff", "How fast it gets thinner upwards, 0 not at all")
		.Property<&FFogComponent::StartDistance>("StartDistance", "Metres from the camera to where it begins")
		.Property<&FFogComponent::MaxOpacity>("MaxOpacity", "From 0 to 1; less than 1 keeps the sky visible")
		.Property<&FFogComponent::SunGlow>("SunGlow", "How much of the directional light it shows around that light");

	Types.RegisterComponent<FMeshRendererComponent>("MeshRenderer", "Draws a mesh at the entity's transform")
		.AssetProperty<&FMeshRendererComponent::MeshId>("Mesh", EAssetType::Mesh)
		.AssetProperty<&FMeshRendererComponent::MaterialId>(
			"Material", EAssetType::Material, "From the Material Editor; it takes the place of what follows")
		.Property<&FMeshRendererComponent::CustomData>("CustomData", "Numbers for the material's Custom Data node")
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
		.Property<&FMeshRendererComponent::MaxDrawDistance>(
			"MaxDrawDistance", "Metres from which on the mesh is not drawn any more, 0 for any distance")
		.Property<&FMeshRendererComponent::bDoubleSided>("DoubleSided", "Draws the back of the surface too");

	Types
		.RegisterComponent<FColliderComponent>("Collider",
											   "Collision shape: solid; a RigidBody, here or above, makes it move")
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
			"CollidesWith", "The layers it collides with; both colliders have to agree", EPropertyFlags::Bits)
		.Property<&FColliderComponent::bAffectsNavigation>(
			"AffectsNavigation", "Characters that find their way walk on it and around it, if it does not move");

	Types
		.RegisterComponent<FNavMeshBoundsComponent>(
			"NavMeshBounds",
			"The box in which characters find their way, over and around the colliders that do not move")
		.Property<&FNavMeshBoundsComponent::Size>("Size", "Metres along each axis, around the entity")
		.Property<&FNavMeshBoundsComponent::AgentRadius>(
			"AgentRadius", "How far characters stay away from walls and edges: their collider's radius")
		.Property<&FNavMeshBoundsComponent::AgentHeight>("AgentHeight", "The room they need above the ground, metres")
		.Property<&FNavMeshBoundsComponent::MaxSlope>("MaxSlope", "The steepest slope they walk on, degrees up to 85")
		.Property<&FNavMeshBoundsComponent::StepHeight>("StepHeight", "The highest step they take, metres");

	Types.RegisterComponent<FRigidBodyComponent>("RigidBody", "Physics body; needs a Collider")
		.Property<&FRigidBodyComponent::Type>("Type")
		.Property<&FRigidBodyComponent::Mass>("Mass", "Kilograms, dynamic bodies only")
		.Property<&FRigidBodyComponent::LinearDamping>("LinearDamping")
		.Property<&FRigidBodyComponent::AngularDamping>("AngularDamping")
		.Property<&FRigidBodyComponent::GravityScale>("GravityScale")
		.Property<&FRigidBodyComponent::bLockRotation>("LockRotation", "Prevents rotation")
		.Property<&FRigidBodyComponent::LinearVelocity>("LinearVelocity", "Metres per second, world space")
		.Property<&FRigidBodyComponent::AngularVelocity>("AngularVelocity", "Radians per second, world space");

	Types
		.RegisterComponent<FCharacterComponent>(
			"Character", "Walks, climbs steps, falls and jumps with its Collider; takes the place of a RigidBody")
		.Property<&FCharacterComponent::Move>(
			"Move", "The velocity to walk with, m/s in world space relative to the ground; Y only without gravity")
		.Property<&FCharacterComponent::Velocity>(
			"Velocity", "The velocity it has, m/s in world space; assign it to jump or be knocked away")
		.Property<&FCharacterComponent::Acceleration>("Acceleration",
													  "How fast Velocity follows Move on the ground, m/s per second")
		.Property<&FCharacterComponent::AirAcceleration>("AirAcceleration", "How fast Velocity follows Move in the air")
		.Property<&FCharacterComponent::MaxSlope>("MaxSlope", "The steepest slope it walks on, degrees from 1 to 85")
		.Property<&FCharacterComponent::StepHeight>("StepHeight", "The highest step it walks up and down, metres")
		.Property<&FCharacterComponent::GravityScale>("GravityScale", "0 makes it fly")
		.Property<&FCharacterComponent::Mass>("Mass", "Kilograms: its weight, and how little impulses move it")
		.Property<&FCharacterComponent::PushForce>("PushForce", "The most it pushes dynamic bodies with, newtons")
		.Property<&FCharacterComponent::bOnGround>(
			"OnGround", "Whether it stands on ground that is not too steep", EPropertyFlags::Transient)
		.Property<&FCharacterComponent::Ground>("Ground", "The entity it stands on", EPropertyFlags::Transient);

	Types
		.RegisterComponent<FJointComponent>(
			"Joint", "Joins the body of its entity, or of the closest parent with one, to another body or the world")
		.Property<&FJointComponent::Type>(
			"Type", "Fixed (glued), Ball (turns), Hinge (turns around Axis), Slider (moves along it) or Distance")
		.Property<&FJointComponent::Connected>("Connected", "The entity that holds this one; none for the world")
		.Property<&FJointComponent::Anchor>("Anchor", "Where the joint is, in local space")
		.Property<&FJointComponent::Axis>("Axis", "Hinge, Slider: what to turn around or move along, in local space")
		.Property<&FJointComponent::ConnectedAnchor>(
			"ConnectedAnchor", "Distance: the other end, in the connected entity's space or the world's")
		.Property<&FJointComponent::bLimits>("Limits", "Keeps Position between LimitMin and LimitMax")
		.Property<&FJointComponent::LimitMin>("LimitMin",
											  "Hinge: degrees, -180 to 0. Slider: metres, 0 or less. Distance: metres")
		.Property<&FJointComponent::LimitMax>("LimitMax",
											  "Hinge: degrees, 0 to 180. Slider: metres, 0 or more. Distance: metres")
		.Property<&FJointComponent::bMotor>("Motor", "Hinge, Slider: drives the joint at MotorSpeed")
		.Property<&FJointComponent::MotorSpeed>("MotorSpeed", "Degrees per second (Hinge) or metres per second")
		.Property<&FJointComponent::MotorForce>("MotorForce", "The motor's limit in newton metres (Hinge) or newtons")
		.Property<&FJointComponent::SpringFrequency>(
			"SpringFrequency", "Makes limits or the distance springs that swing so often a second; 0 is hard")
		.Property<&FJointComponent::SpringDamping>("SpringDamping", "0 swings for long, 1 not at all")
		.Property<&FJointComponent::bCollideConnected>("CollideConnected", "Whether the two bodies collide")
		.Property<&FJointComponent::BreakForce>("BreakForce", "Breaks when pulled harder, in newtons; 0 never does")
		.Property<&FJointComponent::BreakTorque>("BreakTorque",
												 "Breaks when twisted harder, in newton metres; 0 never does")
		.Property<&FJointComponent::bBroken>(
			"Broken", "It broke and holds nothing; set it back to mend it", EPropertyFlags::Transient)
		.Property<&FJointComponent::Position>("Position",
											  "Where the joint is now: degrees (Hinge) or metres (Slider, Distance)",
											  EPropertyFlags::Transient);

	Types
		.RegisterComponent<FAnimationPlayerComponent>("AnimationPlayer",
													  "Plays animations on the skinned meshes of the entity and those "
													  "below it")
		.AssetProperty<&FAnimationPlayerComponent::SkeletonId>(
			"Skeleton", EAssetType::Skeleton, "The model file with the bones")
		.AssetProperty<&FAnimationPlayerComponent::AnimationId>(
			"Animation", EAssetType::Animation, "Another one blends over from the last")
		.Property<&FAnimationPlayerComponent::bPlaying>("Playing")
		.Property<&FAnimationPlayerComponent::bLoop>("Loop", "Starts again at the end")
		.Property<&FAnimationPlayerComponent::PlayRate>("PlayRate", "2 is twice as fast, negative plays backwards")
		.Property<&FAnimationPlayerComponent::Position>("Position", "Seconds into the animation; setting it jumps")
		.Property<&FAnimationPlayerComponent::BlendTime>("BlendTime", "Seconds to blend over to another animation")
		.Property<&FAnimationPlayerComponent::Duration>(
			"Duration", "How long the animation is, in seconds", EPropertyFlags::Transient)
		.Property<&FAnimationPlayerComponent::bFinished>(
			"Finished", "Whether it has come to its end, without Loop", EPropertyFlags::Transient);

	Types
		.RegisterComponent<FAnimationLayerComponent>(
			"AnimationLayer",
			"Plays another animation over that of the closest AnimationPlayer, "
			"here or above, on some of its bones")
		.AssetProperty<&FAnimationLayerComponent::AnimationId>(
			"Animation",
			EAssetType::Animation,
			"Fades in, and out again at its end without Loop, or when there is none")
		.Property<&FAnimationLayerComponent::Bone>(
			"Bone", "It moves this bone and those that hang from it; all if empty", EPropertyFlags::Bone)
		.Property<&FAnimationLayerComponent::Weight>("Weight", "How much it counts, from 0 to 1")
		.Property<&FAnimationLayerComponent::bAdditive>(
			"Additive", "Adds how the animation moves since its first frame to what the bones do anyway")
		.Property<&FAnimationLayerComponent::bPlaying>("Playing")
		.Property<&FAnimationLayerComponent::bLoop>("Loop", "Starts again at the end")
		.Property<&FAnimationLayerComponent::PlayRate>("PlayRate", "2 is twice as fast, negative plays backwards")
		.Property<&FAnimationLayerComponent::Position>("Position", "Seconds into the animation; setting it jumps")
		.Property<&FAnimationLayerComponent::BlendTime>("BlendTime", "Seconds to fade in, out and to another animation")
		.Property<&FAnimationLayerComponent::Duration>(
			"Duration", "How long the animation is, in seconds", EPropertyFlags::Transient)
		.Property<&FAnimationLayerComponent::bFinished>(
			"Finished", "Whether it has come to its end, without Loop", EPropertyFlags::Transient);

	Types
		.RegisterComponent<FBoneAttachmentComponent>("BoneAttachment",
													 "Attaches the entity to a bone of the closest AnimationPlayer "
													 "above it: its Transform is relative to the bone")
		.Property<&FBoneAttachmentComponent::Bone>("Bone", "The bone's name in the model file", EPropertyFlags::Bone);

	Types
		.RegisterComponent<FParticleSystemComponent>("ParticleSystem",
													 "Makes particles, such as fire, smoke, sparks or rain. Each gets "
													 "a value between the two numbers of a range")
		.Property<&FParticleSystemComponent::bPlaying>("Playing", "Makes particles; without, those it has live on")
		.Property<&FParticleSystemComponent::bLoop>("Loop", "Goes on after Duration, with another burst")
		.Property<&FParticleSystemComponent::Duration>("Duration", "Seconds it makes particles for")
		.Property<&FParticleSystemComponent::WarmupTime>("WarmupTime",
														 "Begins as if it had played for that many seconds already")
		.Property<&FParticleSystemComponent::bDestroyWhenFinished>(
			"DestroyWhenFinished", "In a game, destroys the entity with all below it once their particles have ended")
		.Property<&FParticleSystemComponent::SpawnRate>("SpawnRate", "Particles per second")
		.Property<&FParticleSystemComponent::BurstCount>("BurstCount",
														 "Particles at the beginning, and every Duration with Loop")
		.Property<&FParticleSystemComponent::MaxParticles>("MaxParticles", "Makes no new ones while it has as many")
		.Property<&FParticleSystemComponent::Lifetime>("Lifetime", "Seconds, from and to")
		.Property<&FParticleSystemComponent::Shape>("Shape", "Where particles begin and which way they go")
		.Property<&FParticleSystemComponent::ShapeRadius>("ShapeRadius", "Of the cone's bottom or the sphere, metres")
		.Property<&FParticleSystemComponent::ConeAngle>("ConeAngle", "Degrees from +Y up to which they go")
		.Property<&FParticleSystemComponent::ShapeSize>("ShapeSize", "Of the box, metres")
		.Property<&FParticleSystemComponent::Speed>("Speed", "At the beginning, metres per second, from and to")
		.Property<&FParticleSystemComponent::Acceleration>(
			"Acceleration", "In the world, metres per second squared: 0, -9.81, 0 makes them fall")
		.Property<&FParticleSystemComponent::Drag>("Drag", "How fast the air slows them down, per second")
		.Property<&FParticleSystemComponent::bLocalSpace>("LocalSpace", "They move with the entity")
		.Property<&FParticleSystemComponent::Size>("Size", "At the beginning, metres, from and to")
		.Property<&FParticleSystemComponent::EndScale>("EndScale", "The size at the end, times that at the beginning")
		.Property<&FParticleSystemComponent::ScaleDelay>(
			"ScaleDelay", "The part of its life in which one keeps its size before that changes, 0 to 1")
		.Property<&FParticleSystemComponent::Rotation>("Rotation", "At the beginning, degrees, from and to")
		.Property<&FParticleSystemComponent::RotationRate>("RotationRate", "Degrees per second, from and to")
		.Property<&FParticleSystemComponent::Stretch>(
			"Stretch", "Streaks along their way, longer by what they move in this many seconds")
		.Property<&FParticleSystemComponent::StartColor>("StartColor", "Times the texture", EPropertyFlags::Color)
		.Property<&FParticleSystemComponent::EndColor>("EndColor", "Times the texture", EPropertyFlags::Color)
		.Property<&FParticleSystemComponent::FadeIn>("FadeIn", "The part of its life in which one fades in, 0 to 1")
		.Property<&FParticleSystemComponent::Intensity>("Intensity", "Times the colours, above 1 for what glows")
		.Property<&FParticleSystemComponent::Blend>("Blend", "Additive for light, such as fire's")
		.Property<&FParticleSystemComponent::bLit>("Lit", "The scene's lights shine on them, as on smoke")
		.AssetProperty<&FParticleSystemComponent::TextureId>(
			"Texture", EAssetType::Texture, "Without one they are soft round dots")
		.Property<&FParticleSystemComponent::ImageColumns>("ImageColumns", "Into how many images the texture is cut")
		.Property<&FParticleSystemComponent::ImageRows>("ImageRows", "Into how many images the texture is cut")
		.Property<&FParticleSystemComponent::Images>("Images", "Which of them a particle shows")
		.AssetProperty<&FParticleSystemComponent::MeshId>(
			"Mesh", EAssetType::Mesh, "They are copies of it, solid and lit, rather than pictures: debris, shells")
		.Property<&FParticleSystemComponent::Metallic>("Metallic", "Of the mesh, 0 to 1")
		.Property<&FParticleSystemComponent::Roughness>("Roughness", "Of the mesh, 0 to 1")
		.Property<&FParticleSystemComponent::Collision>("Collision", "What becomes of those that hit a collider")
		.Property<&FParticleSystemComponent::Bounce>("Bounce", "How much of their speed they keep when they bounce")
		.Property<&FParticleSystemComponent::Friction>("Friction", "How much surfaces slow down what slides on them")
		.Property<&FParticleSystemComponent::CollisionRadius>(
			"CollisionRadius", "How far from its middle one touches things, times its size")
		.Property<&FParticleSystemComponent::CollisionLayers>(
			"CollisionLayers", "They collide with what is in one of these layers", EPropertyFlags::Bits)
		.Property<&FParticleSystemComponent::TrailTime>(
			"TrailTime", "Each draws the way it came in so many seconds behind it, as a ribbon")
		.Property<&FParticleSystemComponent::TrailWidth>("TrailWidth", "Of that ribbon, times the particle's size")
		.Property<&FParticleSystemComponent::Time>(
			"Time", "Seconds since it began; setting it to 0 begins anew", EPropertyFlags::Transient)
		.Property<&FParticleSystemComponent::NumParticles>(
			"NumParticles", "How many there are", EPropertyFlags::Transient)
		.Property<&FParticleSystemComponent::bFinished>(
			"Finished", "It makes no more and the last one has gone", EPropertyFlags::Transient);

	Types
		.RegisterComponent<FTrailComponent>("Trail",
											"Draws the way the entity has come behind it, as a ribbon that fades: a "
											"sword's swing, a rocket's smoke")
		.Property<&FTrailComponent::bEmitting>("Emitting", "Goes on from where the entity is now")
		.Property<&FTrailComponent::Lifetime>("Lifetime", "Seconds that each piece of it stays")
		.Property<&FTrailComponent::Width>("Width", "Across at the entity, metres")
		.Property<&FTrailComponent::EndScale>("EndScale", "The width at the end, times that at the entity")
		.Property<&FTrailComponent::Facing>("Facing",
											"Camera turns it to the camera, Entity lays its width along the entity's Y "
											"axis, as a sword's blade")
		.Property<&FTrailComponent::MinDistance>("MinDistance", "It gets a point each time the entity moved as far")
		.Property<&FTrailComponent::StartColor>("StartColor", "Times the texture", EPropertyFlags::Color)
		.Property<&FTrailComponent::EndColor>("EndColor", "Times the texture", EPropertyFlags::Color)
		.Property<&FTrailComponent::Intensity>("Intensity", "Times the colours, above 1 for what glows")
		.Property<&FTrailComponent::Blend>("Blend", "Additive for light")
		.Property<&FTrailComponent::bLit>("Lit", "The scene's lights shine on it, as on smoke")
		.AssetProperty<&FTrailComponent::TextureId>(
			"Texture", EAssetType::Texture, "Its top is at the entity; without one the trail is soft at its edges")
		.Property<&FTrailComponent::TextureLength>(
			"TextureLength", "Metres after which the texture is repeated; 0 stretches it over all of the trail")
		.Property<&FTrailComponent::bDestroyWhenFinished>(
			"DestroyWhenFinished", "In a game, destroys the entity once it is not Emitting and the trail has gone");

	Types.RegisterComponent<FAudioSourceComponent>("AudioSource", "Plays a sound from the entity")
		.AssetProperty<&FAudioSourceComponent::SoundId>("Sound", EAssetType::Sound)
		.Property<&FAudioSourceComponent::Group>("Group", "Whose volume it has besides its own")
		.Property<&FAudioSourceComponent::Volume>("Volume", "Linear gain")
		.Property<&FAudioSourceComponent::Pitch>("Pitch", "Playback rate multiplier")
		.Property<&FAudioSourceComponent::bLoop>("Loop")
		.Property<&FAudioSourceComponent::bPlayOnStart>("PlayOnStart")
		.Property<&FAudioSourceComponent::bPlayWhenPaused>("PlayWhenPaused",
														   "Plays on while the game is paused, as a menu's music")
		.Property<&FAudioSourceComponent::bSpatial>("Spatial", "Panned and attenuated by position")
		.Property<&FAudioSourceComponent::Attenuation>("Attenuation")
		.Property<&FAudioSourceComponent::MinDistance>("MinDistance", "Metres of full volume")
		.Property<&FAudioSourceComponent::MaxDistance>("MaxDistance", "Metres beyond which it gets no quieter")
		.Property<&FAudioSourceComponent::Rolloff>("Rolloff", "Strength of the distance falloff")
		.Property<&FAudioSourceComponent::bReverb>("Reverb", "Echoes in reverb zones, if it is spatial");

	Types
		.RegisterComponent<FReverbZoneComponent>("ReverbZone",
												 "A box in which spatial sounds echo while the listener is in it")
		.Property<&FReverbZoneComponent::Size>("Size", "Metres along each axis, around the entity")
		.Property<&FReverbZoneComponent::Volume>("Volume", "How loud echoes are; 1 is about as loud as the sounds")
		.Property<&FReverbZoneComponent::DecayTime>(
			"DecayTime", "Seconds until an echo is gone: 0.5 for a room, 2 for a hall, 6 for a cathedral")
		.Property<&FReverbZoneComponent::Damping>(
			"Damping", "How much faster high tones fade, from 0 (bare stone) to 1 (curtains)")
		.Property<&FReverbZoneComponent::BlendDistance>("BlendDistance",
														"Metres outside the box over which it fades away");

	Types.RegisterComponent<FAudioListenerComponent>("AudioListener", "The ears that hear spatial sounds");

	Types
		.RegisterComponent<FWidgetComponent>(
			"Widget", "A rectangle of the user interface, laid out against its parent widget's or the screen")
		.Property<&FWidgetComponent::AnchorMin>("AnchorMin",
												"Where it hangs from in the parent: 0 to 1, from the top left")
		.Property<&FWidgetComponent::AnchorMax>("AnchorMax",
												"Unlike AnchorMin, it stretches with the parent between them")
		.Property<&FWidgetComponent::Position>("Position", "Where the Alignment point is, from the anchors")
		.Property<&FWidgetComponent::Size>("Size", "Added to the span of the anchors")
		.Property<&FWidgetComponent::Alignment>("Alignment",
												"The point Position places: 0, 0 top left, 1, 1 bottom right")
		.Property<&FWidgetComponent::bVisible>("Visible", "Hides it, and the widgets below it")
		.Property<&FWidgetComponent::Space>(
			"Space", "Screen, or World to hang from its entity's place in the world, as a name over a character")
		.Property<&FWidgetComponent::bHideBehindObjects>("HideBehindObjects",
														 "In the world: what is in front of its entity hides it")
		.Property<&FWidgetComponent::MaxDrawDistance>("MaxDrawDistance",
													  "In the world: hides it from farther away, in metres; 0 never");

	Types.RegisterComponent<FTextBlockComponent>("TextBlock", "Text in the entity's widget")
		.Property<&FTextBlockComponent::Text>("Text", "", EPropertyFlags::MultiLine)
		.AssetProperty<&FTextBlockComponent::FontId>("Font", EAssetType::Font, "None is the engine's, Roboto")
		.Property<&FTextBlockComponent::FontSize>("FontSize", "Em size, in widget units")
		.Property<&FTextBlockComponent::Color>("Color", "Authored for display", EPropertyFlags::Color)
		.Property<&FTextBlockComponent::Justification>("Justification")
		.Property<&FTextBlockComponent::VerticalAlignment>("VerticalAlignment")
		.Property<&FTextBlockComponent::bAutoWrapText>("AutoWrapText",
													   "Breaks lines between words at the widget's width");

	Types.RegisterComponent<FImageComponent>("Image", "An image filling the entity's widget")
		.AssetProperty<&FImageComponent::TextureId>("Texture", EAssetType::Texture, "None draws a rectangle of Color")
		.Property<&FImageComponent::Color>(
			"Color", "Multiplies the texture; authored for display", EPropertyFlags::Color);

	Types
		.RegisterComponent<FProgressBarComponent>(
			"ProgressBar",
			"The filled part of a bar in the entity's widget, over its Image: health, or what has loaded")
		.Property<&FProgressBarComponent::Percent>("Percent", "How much is filled: 0 to 1")
		.Property<&FProgressBarComponent::BarFillType>("BarFillType", "Which way it fills")
		.AssetProperty<&FProgressBarComponent::FillTextureId>(
			"FillTexture", EAssetType::Texture, "Covers the whole bar, and shows where it is filled")
		.Property<&FProgressBarComponent::FillColor>(
			"FillColor", "Multiplies the texture; authored for display", EPropertyFlags::Color)
		.Property<&FProgressBarComponent::BorderPadding>("BorderPadding",
														 "Between the widget's sides and the bar, in widget units")
		.Property<&FProgressBarComponent::bShowsLoading>(
			"ShowsLoading", "For loading scenes: Percent follows the scene that the game is opening");

	Types
		.RegisterComponent<FButtonComponent>("Button",
											 "Makes the entity's widget, with those below it, a button: clicks call "
											 "its actor's OnClicked, and OnButtonClicked of scripts on it or above it")
		.Property<&FButtonComponent::bEnabled>("Enabled", "Otherwise nothing happens to it")
		.Property<&FButtonComponent::HoveredColor>(
			"HoveredColor", "Its Image's colour while the cursor is on it", EPropertyFlags::Color)
		.Property<&FButtonComponent::PressedColor>(
			"PressedColor", "Its Image's colour while it is held down", EPropertyFlags::Color)
		.Property<&FButtonComponent::DisabledColor>(
			"DisabledColor", "Its Image's colour while it is not enabled", EPropertyFlags::Color)
		.Property<&FButtonComponent::bDefaultFocus>("DefaultFocus",
													"Where choosing buttons with a gamepad or the arrow keys begins, "
													"which a menu needs one for: those keys are "
													"the menu's while it is on the screen")
		.Property<&FButtonComponent::State>(
			"State", "What the player does to it while the game plays", EPropertyFlags::Transient);

	Types.RegisterComponent<FScriptComponent>("Script", "Runs C# script classes on the entity")
		.Property<&FScriptComponent::Scripts>(
			"Scripts", "The scripts to run, each a class deriving from PolygonPounder.Script and its field values");

	Types.RegisterComponent<FActorClassComponent>("Actor", "Runs the game's C++ classes and Blueprints on the entity")
		.Property<&FActorClassComponent::Classes>("Classes",
												  "The entity's actor class and the components added to it, each a "
												  "class of the game module (without its A or U "
												  "prefix) and values for its properties",
												  EPropertyFlags::Native);

	Types
		.RegisterComponent<FWorldSettingsComponent>("WorldSettings",
													"What this scene has other than the rest of the project")
		.Property<&FWorldSettingsComponent::GameMode>(
			"GameMode",
			"The class of the scene's rules, a Blueprint or a C++ one without its A, in place of "
			"Project.json's GameMode; None for a scene without a player, such "
			"as a menu",
			EPropertyFlags::GameMode);

	Types
		.RegisterComponent<FLevelStreamingComponent>(
			"LevelStreaming", "Another scene that is below this entity while the camera is near it")
		.Property<&FLevelStreamingComponent::Scene>(
			"Scene", "A scene file of the project, read while the game plays on", EPropertyFlags::SceneFile)
		.Property<&FLevelStreamingComponent::LoadDistance>(
			"LoadDistance", "How near the camera has to come, in metres; 0 for ShouldBeLoaded only")
		.Property<&FLevelStreamingComponent::bShouldBeLoaded>("ShouldBeLoaded",
															  "It is there at any distance, and from the start")
		.Property<&FLevelStreamingComponent::bLoaded>("Loaded", "It is there now", EPropertyFlags::Transient);

	Types
		.RegisterComponent<FLandscapeComponent>(
			"Landscape", "Ground with hills and valleys; solid with a Collider of the shape Mesh")
		.AssetProperty<&FLandscapeComponent::LandscapeId>(
			"Landscape", EAssetType::Landscape, "Its heights and layers, which the Landscape panel changes")
		.ElementProperty<&FLandscapeComponent::Layers, 0, &FLandscapeLayer::Color>(
			"Layer1Color", "Of the first layer, times its texture", EPropertyFlags::Color)
		.ElementAssetProperty<&FLandscapeComponent::Layers, 0, &FLandscapeLayer::TextureId>(
			"Layer1Texture", EAssetType::Texture, "None for one colour")
		.ElementAssetProperty<&FLandscapeComponent::Layers, 0, &FLandscapeLayer::NormalTextureId>(
			"Layer1NormalTexture", EAssetType::Texture, "Small bumps, green up the texture")
		.ElementProperty<&FLandscapeComponent::Layers, 0, &FLandscapeLayer::Roughness>(
			"Layer1Roughness", "0 is as smooth as a mirror, 1 fully rough")
		.ElementProperty<&FLandscapeComponent::Layers, 0, &FLandscapeLayer::TextureSize>(
			"Layer1TextureSize", "Metres that its textures cover before they begin again")
		.ElementProperty<&FLandscapeComponent::Layers, 1, &FLandscapeLayer::Color>(
			"Layer2Color", "Of the second layer, times its texture", EPropertyFlags::Color)
		.ElementAssetProperty<&FLandscapeComponent::Layers, 1, &FLandscapeLayer::TextureId>(
			"Layer2Texture", EAssetType::Texture, "None for one colour")
		.ElementAssetProperty<&FLandscapeComponent::Layers, 1, &FLandscapeLayer::NormalTextureId>(
			"Layer2NormalTexture", EAssetType::Texture, "Small bumps, green up the texture")
		.ElementProperty<&FLandscapeComponent::Layers, 1, &FLandscapeLayer::Roughness>(
			"Layer2Roughness", "0 is as smooth as a mirror, 1 fully rough")
		.ElementProperty<&FLandscapeComponent::Layers, 1, &FLandscapeLayer::TextureSize>(
			"Layer2TextureSize", "Metres that its textures cover before they begin again")
		.ElementProperty<&FLandscapeComponent::Layers, 2, &FLandscapeLayer::Color>(
			"Layer3Color", "Of the third layer, times its texture", EPropertyFlags::Color)
		.ElementAssetProperty<&FLandscapeComponent::Layers, 2, &FLandscapeLayer::TextureId>(
			"Layer3Texture", EAssetType::Texture, "None for one colour")
		.ElementAssetProperty<&FLandscapeComponent::Layers, 2, &FLandscapeLayer::NormalTextureId>(
			"Layer3NormalTexture", EAssetType::Texture, "Small bumps, green up the texture")
		.ElementProperty<&FLandscapeComponent::Layers, 2, &FLandscapeLayer::Roughness>(
			"Layer3Roughness", "0 is as smooth as a mirror, 1 fully rough")
		.ElementProperty<&FLandscapeComponent::Layers, 2, &FLandscapeLayer::TextureSize>(
			"Layer3TextureSize", "Metres that its textures cover before they begin again")
		.ElementProperty<&FLandscapeComponent::Layers, 3, &FLandscapeLayer::Color>(
			"Layer4Color", "Of the fourth layer, times its texture", EPropertyFlags::Color)
		.ElementAssetProperty<&FLandscapeComponent::Layers, 3, &FLandscapeLayer::TextureId>(
			"Layer4Texture", EAssetType::Texture, "None for one colour")
		.ElementAssetProperty<&FLandscapeComponent::Layers, 3, &FLandscapeLayer::NormalTextureId>(
			"Layer4NormalTexture", EAssetType::Texture, "Small bumps, green up the texture")
		.ElementProperty<&FLandscapeComponent::Layers, 3, &FLandscapeLayer::Roughness>(
			"Layer4Roughness", "0 is as smooth as a mirror, 1 fully rough")
		.ElementProperty<&FLandscapeComponent::Layers, 3, &FLandscapeLayer::TextureSize>(
			"Layer4TextureSize", "Metres that its textures cover before they begin again")
		.Property<&FLandscapeComponent::bCastShadows>("CastShadows", "Its hills keep the sun from the valleys");
}
