#include "Editor/PlaceActors.h"

#include "Core/Log.h"
#include "Core/SceneSerializer.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Gameplay/Actor.h"
#include "Gameplay/ClassRegistry.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>

namespace
{
/** Adds Offset to the vector under Name, which is 0 when it is missing. What is malformed stays as it is. */
template <typename TVector>
void MoveProperty(FJson& Component, const char* Name, const TVector& Offset)
{
	if (!Component.is_object())
	{
		return;
	}
	FJson& Value = Component[Name];
	if (Value.is_null())
	{
		Value = FJson::array();
		Value.insert(Value.end(), static_cast<size_t>(TVector::length()), 0.0f);
	}
	if (!Value.is_array() || Value.size() != static_cast<size_t>(TVector::length()) ||
		!std::all_of(Value.begin(), Value.end(), [](const FJson& Element) { return Element.is_number(); }))
	{
		return;
	}
	for (glm::length_t Index = 0; Index < TVector::length(); ++Index)
	{
		FJson& Element = Value[static_cast<size_t>(Index)];
		Element = Element.get<float>() + Offset[Index];
	}
}

/** Whether a document's Widget component hangs from its entity's place in the world (EWidgetSpace::World). */
bool IsInWorld(const FJson& Widget)
{
	const auto Space = Widget.is_object() ? Widget.find("Space") : Widget.end();
	return Space != Widget.end() && *Space == "World";
}

/** Moves an entity that has a Widget component on the screen, unless it stretches with it. */
void MoveWidget(FJson& Widget, const glm::vec2& Offset)
{
	const FJson Corner = FJson::array({0.0f, 0.0f});
	if (Widget.is_object() && Widget.value("AnchorMin", Corner) == Widget.value("AnchorMax", Corner))
	{
		MoveProperty(Widget, "Position", Offset);
	}
}

bool ContainsIgnoringCase(std::string_view Text, std::string_view Part)
{
	const auto Lower = [](char Character)
	{ return static_cast<char>(std::tolower(static_cast<unsigned char>(Character))); };
	return std::search(Text.begin(),
					   Text.end(),
					   Part.begin(),
					   Part.end(),
					   [&Lower](char A, char B) { return Lower(A) == Lower(B); }) != Text.end();
}

/** A shape of Unreal's Basic Shapes: a built-in mesh with a collider of its size, so it is solid. */
FPlaceableActor MakeShape(std::string Name, const char* Mesh, FJson Collider, float Lift)
{
	return {std::move(Name),
			"Shapes",
			"A built-in mesh, solid: add a RigidBody to make it fall",
			FJson{{"MeshRenderer", FJson{{"Mesh", Mesh}}}, {"Collider", std::move(Collider)}},
			Lift};
}

FPlaceableActor MakeEffect(std::string Name,
						   std::string Tooltip,
						   FJson ParticleSystem,
						   float Lift = 0.0f,
						   std::vector<FPlaceableActor> Children = {})
{
	return {std::move(Name),
			"Visual Effects",
			std::move(Tooltip),
			FJson{{"ParticleSystem", std::move(ParticleSystem)}},
			Lift,
			std::move(Children)};
}

/** Values for a particle system whose particles are the built-in puffs of smoke. */
FJson MakePuffs(const FJson& Values)
{
	FJson Puffs{{"Texture", "builtin:Smoke"}, {"ImageColumns", 2}, {"ImageRows", 2}};
	Puffs.update(Values);
	return Puffs;
}

/** Grey, and lit by the scene, getting larger and thinner as it rises. */
FJson MakeSmoke()
{
	return MakePuffs(FJson{{"WarmupTime", 5.0f},
						   {"SpawnRate", 10.0f},
						   {"Lifetime", FJson::array({3.0f, 5.0f})},
						   {"ShapeRadius", 0.15f},
						   {"ConeAngle", 10.0f},
						   {"Speed", FJson::array({0.6f, 1.0f})},
						   {"Acceleration", FJson::array({0.08f, 0.05f, 0.0f})},
						   {"Size", FJson::array({0.5f, 0.8f})},
						   {"EndScale", 3.5f},
						   {"RotationRate", FJson::array({-20.0f, 20.0f})},
						   {"StartColor", FJson::array({0.35f, 0.35f, 0.35f, 0.5f})},
						   {"EndColor", FJson::array({0.45f, 0.45f, 0.45f, 0.0f})},
						   {"FadeIn", 0.15f},
						   {"Lit", true}});
}

/** Glowing streaks that fly up and fall. */
FJson MakeSparks()
{
	return FJson{{"SpawnRate", 40.0f},
				 {"Lifetime", FJson::array({0.4f, 1.0f})},
				 {"ShapeRadius", 0.05f},
				 {"ConeAngle", 40.0f},
				 {"Speed", FJson::array({2.0f, 5.0f})},
				 {"Acceleration", FJson::array({0.0f, -9.81f, 0.0f})},
				 {"Drag", 0.5f},
				 {"Size", FJson::array({0.02f, 0.035f})},
				 {"EndScale", 0.3f},
				 {"Stretch", 0.03f},
				 {"StartColor", FJson::array({1.0f, 0.6f, 0.2f, 1.0f})},
				 {"EndColor", FJson::array({1.0f, 0.2f, 0.03f, 1.0f})},
				 {"FadeIn", 0.0f},
				 {"Intensity", 8.0f},
				 {"Blend", "Additive"},
				 {"Collision", "Bounce"}};
}

/** Pieces of something that broke, which fly up, fall, and lie there for a while. */
FJson MakeDebris()
{
	return FJson{{"Loop", false},
				 {"Duration", 0.1f},
				 {"SpawnRate", 0.0f},
				 {"BurstCount", 30},
				 {"Lifetime", FJson::array({3.0f, 5.0f})},
				 {"ShapeRadius", 0.2f},
				 {"ConeAngle", 60.0f},
				 {"Speed", FJson::array({2.0f, 6.0f})},
				 {"Acceleration", FJson::array({0.0f, -9.81f, 0.0f})},
				 {"Size", FJson::array({0.04f, 0.14f})},
				 {"EndScale", 0.0f},
				 {"ScaleDelay", 0.9f},
				 {"RotationRate", FJson::array({-720.0f, 720.0f})},
				 {"StartColor", FJson::array({0.35f, 0.33f, 0.3f, 1.0f})},
				 {"EndColor", FJson::array({0.35f, 0.33f, 0.3f, 1.0f})},
				 {"Mesh", "builtin:Cube"},
				 {"Collision", "Bounce"}};
}

FPlaceableActor MakeFire()
{
	// Stretched along their way up, the puffs are tongues of flame.
	FJson Flames = MakePuffs(FJson{{"WarmupTime", 1.5f},
								   {"SpawnRate", 60.0f},
								   {"Lifetime", FJson::array({0.6f, 1.2f})},
								   {"ShapeRadius", 0.25f},
								   {"ConeAngle", 4.0f},
								   {"Speed", FJson::array({0.6f, 1.6f})},
								   {"Acceleration", FJson::array({0.0f, 1.2f, 0.0f})},
								   {"Size", FJson::array({0.35f, 0.55f})},
								   {"EndScale", 0.3f},
								   {"Stretch", 0.3f},
								   {"StartColor", FJson::array({1.0f, 0.3f, 0.04f, 0.3f})},
								   {"EndColor", FJson::array({1.0f, 0.08f, 0.0f, 0.0f})},
								   {"FadeIn", 0.2f},
								   {"Intensity", 2.6f},
								   {"Blend", "Additive"}});
	// Thin and dark, and above the flames, whose light is bright there.
	FJson Smoke = MakeSmoke();
	Smoke.update(FJson{{"Speed", FJson::array({0.8f, 1.2f})},
					   {"Size", FJson::array({0.4f, 0.6f})},
					   {"StartColor", FJson::array({0.2f, 0.2f, 0.2f, 0.35f})},
					   {"EndColor", FJson::array({0.35f, 0.35f, 0.35f, 0.0f})},
					   {"FadeIn", 0.3f}});
	FJson Embers = MakeSparks();
	Embers.update(FJson{{"SpawnRate", 8.0f},
						{"Lifetime", FJson::array({1.0f, 2.0f})},
						{"ShapeRadius", 0.2f},
						{"ConeAngle", 25.0f},
						{"Speed", FJson::array({0.8f, 1.8f})},
						{"Acceleration", FJson::array({0.1f, 0.6f, 0.0f})},
						{"Size", FJson::array({0.015f, 0.025f})}});
	return MakeEffect(
		"Fire",
		"Flames with smoke, embers and the light they give: a camp fire. Scale it for a torch or a blaze",
		std::move(Flames),
		0.15f,
		{MakeEffect("Smoke", "", std::move(Smoke), 1.4f),
		 MakeEffect("Embers", "", std::move(Embers), 0.2f),
		 {"Light",
		  "",
		  "",
		  FJson{{"PointLight",
				 FJson{{"Color", FJson::array({1.0f, 0.5f, 0.2f})}, {"Intensity", 4.0f}, {"AttenuationRadius", 8.0f}}}},
		  0.4f}});
}

FPlaceableActor MakeExplosion()
{
	const auto MakeOnce = [](FJson Values, const FJson& Others)
	{
		Values.update(FJson{{"Loop", false}, {"Duration", 0.1f}, {"WarmupTime", 0.0f}, {"SpawnRate", 0.0f}});
		Values.update(Others);
		return Values;
	};
	FJson Fireball = MakeOnce(MakePuffs(FJson::object()),
							  FJson{{"DestroyWhenFinished", true},
									{"BurstCount", 40},
									{"Lifetime", FJson::array({0.3f, 0.7f})},
									{"Shape", "Sphere"},
									{"ShapeRadius", 0.3f},
									{"Speed", FJson::array({2.0f, 7.0f})},
									{"Drag", 5.0f},
									{"Size", FJson::array({0.7f, 1.3f})},
									{"EndScale", 1.8f},
									{"RotationRate", FJson::array({-90.0f, 90.0f})},
									{"StartColor", FJson::array({1.0f, 0.5f, 0.15f, 0.8f})},
									{"EndColor", FJson::array({0.8f, 0.08f, 0.01f, 0.0f})},
									{"FadeIn", 0.0f},
									{"Intensity", 4.0f},
									{"Blend", "Additive"}});
	FJson Smoke = MakeOnce(MakeSmoke(),
						   FJson{{"BurstCount", 30},
								 {"Lifetime", FJson::array({1.5f, 3.0f})},
								 {"Shape", "Sphere"},
								 {"ShapeRadius", 0.5f},
								 {"Speed", FJson::array({2.0f, 5.0f})},
								 {"Acceleration", FJson::array({0.0f, 0.8f, 0.0f})},
								 {"Drag", 3.0f},
								 {"Size", FJson::array({0.8f, 1.4f})},
								 {"EndScale", 2.2f},
								 {"StartColor", FJson::array({0.12f, 0.11f, 0.1f, 0.8f})},
								 {"EndColor", FJson::array({0.3f, 0.3f, 0.3f, 0.0f})}});
	FJson Sparks = MakeOnce(MakeSparks(),
							FJson{{"BurstCount", 80},
								  {"Lifetime", FJson::array({0.5f, 1.4f})},
								  {"Shape", "Sphere"},
								  {"ShapeRadius", 0.2f},
								  {"Speed", FJson::array({5.0f, 14.0f})},
								  {"Drag", 1.0f}});
	FJson Debris = MakeDebris();
	Debris.update(FJson{{"Speed", FJson::array({4.0f, 9.0f})},
						{"StartColor", FJson::array({0.12f, 0.11f, 0.1f, 1.0f})},
						{"EndColor", FJson::array({0.12f, 0.11f, 0.1f, 1.0f})},
						{"TrailTime", 0.3f},
						{"TrailWidth", 0.8f}});
	return MakeEffect("Explosion",
					  "A burst of fire, smoke, sparks and debris that plays once, and in a game goes when it is over. "
					  "Save it as a prefab "
					  "for the game's code to spawn. The editor repeats it while it is selected",
					  std::move(Fireball),
					  0.5f,
					  {MakeEffect("Smoke", "", std::move(Smoke)),
					   MakeEffect("Sparks", "", std::move(Sparks)),
					   MakeEffect("Debris", "", std::move(Debris))});
}

/** A widget in the middle of the screen, or where Widget's values put it, with the components that fill it. */
FPlaceableActor MakeWidget(std::string Name, std::string Tooltip, const FJson& Widget, FJson Components)
{
	const FJson Middle = FJson::array({0.5f, 0.5f});
	FJson Values{{"AnchorMin", Middle}, {"AnchorMax", Middle}, {"Alignment", Middle}};
	Values.update(Widget);
	Components["Widget"] = std::move(Values);
	return {std::move(Name), "User Interface", std::move(Tooltip), std::move(Components), 0.0f};
}

/** A text in the world, its feet at its entity's place, as high as it would be over somebody standing there. */
FPlaceableActor MakeNameTag()
{
	return {
		"Name Tag",
		"User Interface",
		"A text over a place in the world, such as a character's head: drag it onto the character in the Outliner to "
		"make it follow",
		FJson{
			{"Widget",
			 FJson{{"Space", "World"},
				   {"Alignment", FJson::array({0.5f, 1.0f})},
				   {"Size", FJson::array({300.0f, 40.0f})}}},
			{"TextBlock",
			 FJson{
				 {"Text", "Name"}, {"FontSize", 28.0f}, {"Justification", "Center"}, {"VerticalAlignment", "Bottom"}}}},
		2.0f};
}
} // namespace

std::optional<FPlaceableActor> FindPlaceableClass(const FClassRegistry& Classes, std::string_view ClassName)
{
	const UClass* const Class = Classes.Find(ClassName);
	if (Class == nullptr || !Class->IsPlaceable() || !Class->IsChildOf(AActor::StaticClass()))
	{
		return std::nullopt;
	}
	return FPlaceableActor{Class->GetName(),
						   PlaceActorCategories.back(),
						   Class->GetDescription(),
						   FJson{{"Actor", FJson{{"Classes", FJson::array({FJson{{"Class", Class->GetName()}}})}}}},
						   0.0f};
}

std::vector<FPlaceableActor> GetPlaceableActors(const FClassRegistry& Classes)
{
	// The sun of new projects: from above, a little from the front and the left.
	const glm::quat SunRotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f)), glm::vec3(0.0f, 1.0f, 0.0f));

	// The sine, and cosine, of half the angle: what a quaternion that turns by a quarter has. Around -X, -Z points
	// down.
	const float HalfOfQuarterTurn = glm::one_over_root_two<float>();

	std::vector<FPlaceableActor> Actors = {
		{"Empty Actor",
		 "Basic",
		 "An entity with only a transform, to hold others, or C++ classes and Blueprints in an Actor component",
		 FJson::object(),
		 0.0f},
		{"Camera", "Basic", "A camera, at eye height", FJson{{"Camera", FJson::object()}}, 1.7f},
		{"Player Start",
		 "Basic",
		 "Where the game mode puts the player's pawn when the game starts, facing the way it faces",
		 FJson{{"Actor", FJson{{"Classes", FJson::array({FJson{{"Class", "PlayerStart"}}})}}}},
		 0.0f},
		{"World Settings",
		 "Basic",
		 "What this scene has other than the rest of the project: its own GameMode, or None for a menu",
		 FJson{{"WorldSettings", FJson::object()}},
		 0.0f},
		{"Landscape",
		 "Basic",
		 "Ground with hills and valleys, 512 m along each side, flat at first. The Landscape panel changes it, and "
		 "makes others",
		 MakeLandscapeComponents("builtin:Landscape"),
		 0.0f},
		{"Directional Light",
		 "Lights",
		 "Light from far away, such as the sun's, along the entity's -Z axis, with shadows",
		 FJson{{"Transform",
				FJson{{"Rotation", FJson::array({SunRotation.x, SunRotation.y, SunRotation.z, SunRotation.w})}}},
			   {"DirectionalLight", FJson::object()}},
		 3.0f},
		{"Point Light",
		 "Lights",
		 "Light all around from where it stands, such as a lamp's or a torch's, with shadows. Its AttenuationRadius is "
		 "how far it reaches",
		 FJson{{"PointLight", FJson::object()}},
		 2.0f},
		{"Spot Light",
		 "Lights",
		 "Light in a cone along the entity's -Z axis, such as a headlight's or a stage light's, with shadows. It "
		 "points "
		 "down at first",
		 FJson{{"Transform", FJson{{"Rotation", FJson::array({-HalfOfQuarterTurn, 0.0f, 0.0f, HalfOfQuarterTurn})}}},
			   {"SpotLight", FJson::object()}},
		 3.0f},
		{"Environment",
		 "Lights",
		 "Light and a sky from an HDR panorama, which it needs: set its Map",
		 FJson{{"Environment", FJson::object()}},
		 3.0f},
		{"Fog",
		 "Lights",
		 "Fog over the whole scene and the sky behind it, denser below its own height and thinner above",
		 FJson{{"Fog", FJson::object()}},
		 1.0f},
		MakeShape("Cube", "builtin:Cube", FJson::object(), 0.5f),
		MakeShape("Sphere", "builtin:Sphere", FJson{{"Shape", "Sphere"}}, 0.5f),
		MakeShape("Plane", "builtin:Plane", FJson{{"Shape", "Mesh"}}, 0.0f),
		MakeEffect(
			"Particle System",
			"Pictures that face the camera, made one after the other, each with a life of its own: what fire, smoke, "
			"sparks, dust or magic are made of",
			FJson::object()),
		MakeFire(),
		MakeEffect("Smoke",
				   "Smoke that rises and thins out, lit by the scene. Lighter colours make it steam",
				   MakeSmoke(),
				   0.1f),
		MakeEffect("Sparks",
				   "Glowing sparks that fly up, fall and bounce off what is there, as from a broken cable",
				   MakeSparks(),
				   0.1f),
		MakeEffect("Debris",
				   "Pieces that fly off once, bounce and come to rest, as when something breaks. They are copies of a "
				   "Mesh: give it one of a stone, a splinter or a shell",
				   MakeDebris(),
				   0.2f),
		MakeExplosion(),
		{"Trail",
		 "Visual Effects",
		 "A ribbon that is left behind by what it is put on in the Outliner: a sword's swing, smoke behind a rocket",
		 FJson{{"Trail", FJson::object()}},
		 0.0f},
		MakeEffect("Rain",
				   "Rain on 20 x 20 m, from 8 m above: put it below the player's camera in the Outliner to have it "
				   "everywhere",
				   FJson{{"WarmupTime", 1.0f},
						 {"SpawnRate", 1500.0f},
						 {"MaxParticles", 3000},
						 {"Lifetime", FJson::array({0.8f, 0.9f})},
						 {"Shape", "Box"},
						 {"ShapeSize", FJson::array({20.0f, 0.5f, 20.0f})},
						 {"Speed", FJson::array({-10.0f, -9.0f})},
						 {"Size", FJson::array({0.015f, 0.025f})},
						 {"Stretch", 0.04f},
						 {"StartColor", FJson::array({0.7f, 0.8f, 0.9f, 0.5f})},
						 {"EndColor", FJson::array({0.7f, 0.8f, 0.9f, 0.5f})},
						 {"Lit", true},
						 {"Collision", "End"}},
				   8.0f),
		{"Box Trigger",
		 "Volumes",
		 "An invisible box that reports what enters and leaves it, without stopping it",
		 FJson{{"Collider", FJson{{"IsTrigger", true}}}},
		 0.5f},
		{"Sphere Trigger",
		 "Volumes",
		 "An invisible sphere that reports what enters and leaves it, without stopping it",
		 FJson{{"Collider", FJson{{"Shape", "Sphere"}, {"IsTrigger", true}}}},
		 0.5f},
		{"Nav Mesh Bounds Volume",
		 "Volumes",
		 "The box in which AI controllers find ways for their characters: put it around the ground they walk on, "
		 "and set its Size. P shows where they can go",
		 FJson{{"NavMeshBounds", FJson::object()}},
		 0.0f},
		{"Reverb Volume",
		 "Volumes",
		 "A box in which sounds echo while the listener is in it, such as a cave or a hall: put it around the "
		 "room, and set its DecayTime",
		 FJson{{"ReverbZone", FJson::object()}},
		 0.0f},
		{"Streamed Level",
		 "Volumes",
		 "Another scene that is here while the camera is near, for worlds that are too large to be there as a whole: "
		 "set its Scene and LoadDistance. It comes when the game plays",
		 FJson{{"LevelStreaming", FJson::object()}},
		 0.0f},
		{"Music",
		 "Audio",
		 "A sound that is heard the same everywhere, over and over, in the volume of the Music group: set its Sound",
		 FJson{{"AudioSource", FJson{{"Group", "Music"}, {"Loop", true}, {"PlayOnStart", true}, {"Spatial", false}}}},
		 0.0f},
		{"Ambient Sound",
		 "Audio",
		 "A sound that plays where it stands, from the start and over and over: set its Sound",
		 FJson{{"AudioSource", FJson{{"Loop", true}, {"PlayOnStart", true}}}},
		 0.0f},
		MakeWidget("Text",
				   "A text over the game: drag it in the viewport, and set what it says in its TextBlock",
				   FJson{{"Size", FJson::array({400.0f, 60.0f})}},
				   FJson{{"TextBlock",
						  FJson{{"Text", "Text"},
								{"FontSize", 40.0f},
								{"Justification", "Center"},
								{"VerticalAlignment", "Center"}}}}),
		MakeWidget("Image",
				   "A picture over the game, or without a texture a rectangle of its colour",
				   FJson{{"Size", FJson::array({200.0f, 200.0f})}},
				   FJson{{"Image", FJson::object()}}),
		MakeWidget(
			"Progress Bar",
			"A bar over the game that fills as the Percent of its ProgressBar goes from 0 to 1: health, or what has "
			"loaded",
			FJson{{"Size", FJson::array({400.0f, 32.0f})}},
			FJson{{"Image", FJson{{"Color", FJson::array({0.2f, 0.2f, 0.2f, 0.8f})}}},
				  {"ProgressBar",
				   FJson{{"Percent", 0.5f},
						 {"FillColor", FJson::array({0.1f, 0.35f, 0.75f, 1.0f})},
						 {"BorderPadding", FJson::array({4.0f, 4.0f})}}}}),
		MakeWidget(
			"Button",
			"A button over the game: clicks call its actor's OnClicked in C++, and OnButtonClicked of C# scripts "
			"on it or above it",
			FJson{{"Size", FJson::array({240.0f, 64.0f})}},
			FJson{{"Image", FJson{{"Color", FJson::array({0.1f, 0.35f, 0.75f, 1.0f})}}},
				  {"TextBlock",
				   FJson{{"Text", "Button"},
						 {"FontSize", 32.0f},
						 {"Justification", "Center"},
						 {"VerticalAlignment", "Center"}}},
				  {"Button",
				   FJson{{"HoveredColor", FJson::array({0.2f, 0.48f, 0.9f, 1.0f})},
						 {"PressedColor", FJson::array({0.06f, 0.24f, 0.55f, 1.0f})},
						 {"DisabledColor", FJson::array({0.3f, 0.3f, 0.3f, 0.6f})}}}}),
		MakeNameTag(),
		MakeWidget("Canvas Panel",
				   "A widget as large as the screen that shows nothing itself: put others below it in the Outliner to "
				   "show and hide them together",
				   FJson{{"AnchorMin", FJson::array({0.0f, 0.0f})},
						 {"AnchorMax", FJson::array({1.0f, 1.0f})},
						 {"Size", FJson::array({0.0f, 0.0f})}},
				   FJson::object()),
	};

	for (const UClass* Class : Classes.GetClasses())
	{
		std::optional<FPlaceableActor> Actor = FindPlaceableClass(Classes, Class->GetName());
		if (Actor && Class->GetName() != AActor::StaticClass()->GetName())
		{
			Actors.push_back(std::move(*Actor));
		}
	}
	return Actors;
}

namespace
{
/** Adds Actor and what is below it to a document's entities. */
void AddEntities(const FPlaceableActor& Actor, std::optional<size_t> Parent, FJson& Entities)
{
	FJson Components = Actor.Components.is_object() ? Actor.Components : FJson::object();
	FJson& Transform = Components["Transform"];
	if (!Transform.is_object())
	{
		Transform = FJson::object();
	}
	Transform["Position"] = FJson::array({0.0f, Actor.Lift, 0.0f});

	const size_t Id = Entities.size();
	FJson Entity{{"Id", Id}, {"Name", Actor.Name}};
	if (Parent)
	{
		Entity["Parent"] = *Parent;
	}
	Entity["Components"] = std::move(Components);
	Entities.push_back(std::move(Entity));
	for (const FPlaceableActor& Child : Actor.Children)
	{
		AddEntities(Child, Id, Entities);
	}
}

/** True for a document's entity without a parent; false for what is no entity at all. */
bool IsRoot(const FJson& Entity)
{
	if (!Entity.is_object())
	{
		return false;
	}
	const auto Parent = Entity.find("Parent");
	return Parent == Entity.end() || Parent->is_null();
}
} // namespace

FJson MakeLandscapeComponents(const std::string& Reference)
{
	return FJson{{"Landscape", FJson{{"Landscape", Reference}}}, {"Collider", FJson{{"Shape", "Mesh"}}}};
}

FJson MakePlaceableDocument(const FPlaceableActor& Actor)
{
	FJson Entities = FJson::array();
	AddEntities(Actor, std::nullopt, Entities);
	return FJson{{"Format", FSceneSerializer::FormatName},
				 {"Version", FSceneSerializer::FormatVersion},
				 {"Entities", std::move(Entities)}};
}

std::string GetPlaceDescription(const FJson& Document)
{
	const auto Entities = Document.is_object() ? Document.find("Entities") : Document.end();
	if (Entities != Document.end() && Entities->is_array())
	{
		for (const FJson& Entity : *Entities)
		{
			if (!IsRoot(Entity))
			{
				continue;
			}
			if (const auto Name = Entity.find("Name");
				Name != Entity.end() && Name->is_string() && !Name->get<std::string>().empty())
			{
				return "Place " + Name->get<std::string>();
			}
		}
	}
	return "Place Prefab";
}

FEntity PlaceDocument(FEditorSession& Session,
					  const FJson& Document,
					  const FPlacementOffset& Offset,
					  std::string& OutError,
					  std::vector<std::string>& OutWarnings)
{
	// The roots move; their children go with them. What is malformed is left for the loader to report.
	FJson Moved = Document;
	const auto Entities = Moved.is_object() ? Moved.find("Entities") : Moved.end();
	if (Entities != Moved.end() && Entities->is_array())
	{
		for (FJson& Entity : *Entities)
		{
			if (!IsRoot(Entity))
			{
				continue;
			}
			FJson& Components = Entity["Components"];
			if (Components.is_null())
			{
				Components = FJson::object();
			}
			if (!Components.is_object())
			{
				continue;
			}
			if (const auto Widget = Components.find("Widget"); Widget != Components.end() && !IsInWorld(*Widget))
			{
				MoveWidget(*Widget, Offset.Widget);
				continue;
			}
			FJson& Transform = Components["Transform"];
			if (Transform.is_null())
			{
				Transform = FJson::object();
			}
			MoveProperty(Transform, "Position", Offset.World);
		}
	}

	Session.BeginEditGroup(GetPlaceDescription(Document));
	const FEntity Root = Session.InstantiatePrefab(Moved, NullEntity, OutError, OutWarnings);
	Session.EndEditGroup();
	if (Root.IsNull() && OutError.empty())
	{
		OutError = "There is nothing in it to place";
	}
	return Root;
}

FEntity PlaceDocumentAndLog(FEditorSession& Session,
							const FJson& Document,
							const FPlacementOffset& Offset,
							const std::string& Source)
{
	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Root = PlaceDocument(Session, Document, Offset, Error, Warnings);
	if (!Error.empty())
	{
		PP_LOG(Editor, Error, "Cannot place %s: %s", Source.c_str(), Error.c_str());
	}
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", Source.c_str(), Warning.c_str());
	}
	return Root;
}

std::optional<FJson> FPlaceActorsPanel::Draw(const FClassRegistry& Classes)
{
	std::optional<FJson> Clicked;
	if (!ImGui::Begin(PlaceActorsPanelName))
	{
		ImGui::End();
		return Clicked;
	}
	ImGui::SetNextItemWidth(-1.0f);
	EditorInputText("##Search", Search, ImGuiInputTextFlags_None, "Search");
	ImGui::SetItemTooltip("Searches every category");

	// The categories down the left, as Unreal's tabs are, and what the chosen one has to their right.
	const std::vector<FPlaceableActor> Actors = GetPlaceableActors(Classes);
	float CategoryWidth = 0.0f;
	for (const char* Name : PlaceActorCategories)
	{
		CategoryWidth = std::max(CategoryWidth, ImGui::CalcTextSize(Name).x);
	}
	CategoryWidth += ImGui::GetStyle().FramePadding.x * 4.0f;
	ImGui::BeginGroup();
	for (const char* Name : PlaceActorCategories)
	{
		if (ImGui::Selectable(
				Name, Search.empty() && Category == Name, ImGuiSelectableFlags_None, ImVec2(CategoryWidth, 0.0f)))
		{
			Category = Name;
			Search.clear();
		}
	}
	ImGui::EndGroup();
	ImGui::SameLine();
	ImGui::BeginGroup();
	bool bAny = false;
	for (const FPlaceableActor& Actor : Actors)
	{
		if (Search.empty() ? Actor.Category != Category : !ContainsIgnoringCase(Actor.Name, Search))
		{
			continue;
		}
		bAny = true;
		ImGui::PushID(Actor.Category.c_str());
		if (ImGui::Selectable(Actor.Name.c_str()))
		{
			Clicked = MakePlaceableDocument(Actor);
		}
		if (!Actor.Tooltip.empty())
		{
			ImGui::SetItemTooltip("%s", Actor.Tooltip.c_str());
		}
		if (ImGui::BeginDragDropSource())
		{
			const std::string Payload = WriteJson(MakePlaceableDocument(Actor), false);
			ImGui::SetDragDropPayload(EditorDragPlaceActor, Payload.data(), Payload.size());
			ImGui::TextUnformatted(Actor.Name.c_str());
			ImGui::EndDragDropSource();
		}
		ImGui::PopID();
	}
	if (!bAny)
	{
		ImGui::TextDisabled(Search.empty() ? "Nothing here" : "Nothing found");
	}
	ImGui::EndGroup();
	ImGui::End();
	return Clicked;
}
