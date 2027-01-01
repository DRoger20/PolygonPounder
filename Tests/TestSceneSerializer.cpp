#include <doctest/doctest.h>

#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>

namespace
{
/** Test-only component with an entity reference, an int, a string and a transient property. */
struct FFollowerComponent
{
	FEntity Target = NullEntity;
	std::string Note = "None";
	int32 Priority = 0;
	uint32 Flags = 0;
	glm::vec4 Debug{0.0f};
};

class FTestAssets final : public IAssetResolver
{
public:
	void Add(EAssetType Type, uint32 Id, std::string Path) { Entries.emplace_back(Type, Id, std::move(Path)); }

	std::string GetAssetPath(EAssetType Type, uint32 Id) const override
	{
		for (const auto& [EntryType, EntryId, Path] : Entries)
		{
			if (EntryType == Type && EntryId == Id)
			{
				return Path;
			}
		}
		return {};
	}

	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override
	{
		++NumResolves;
		for (const auto& [EntryType, EntryId, EntryPath] : Entries)
		{
			if (EntryType == Type && EntryPath == Path)
			{
				return EntryId;
			}
		}
		return InvalidAssetId;
	}

	int32 NumResolves = 0;

private:
	std::vector<std::tuple<EAssetType, uint32, std::string>> Entries;
};

struct FSerializerFixture
{
	FTypeRegistry Types;
	FTestAssets Assets;
	FScene Scene;

	FSerializerFixture()
	{
		RegisterEngineTypes(Types);
		Types.RegisterComponent<FFollowerComponent>("Follower", "Test component")
			.Property<&FFollowerComponent::Target>("Target")
			.Property<&FFollowerComponent::Note>("Note")
			.Property<&FFollowerComponent::Priority>("Priority")
			.Property<&FFollowerComponent::Flags>("Flags")
			.Property<&FFollowerComponent::Debug>("Debug", "", EPropertyFlags::Transient);
		Assets.Add(EAssetType::Mesh, 3, "Meshes/Crate.mesh");
		Assets.Add(EAssetType::Texture, 5, "Textures/Wood.png");
		Assets.Add(EAssetType::Sound, 0, "Sounds/Jump.wav");
		Assets.Add(EAssetType::Environment, 1, "Hdr/Sky.hdr");
	}

	FSceneSerializer Serializer() { return FSceneSerializer(Types, &Assets); }

	template <typename T>
	T& Get(FScene& InScene, FEntity Entity)
	{
		return InScene.GetRegistry().GetComponent<T>(Entity);
	}

	template <typename T>
	T& Add(FEntity Entity)
	{
		return Scene.GetRegistry().AddComponent<T>(Entity);
	}

	static std::vector<std::string> Names(const FScene& InScene, const std::vector<FEntity>& Entities)
	{
		std::vector<std::string> Result;
		for (FEntity Entity : Entities)
		{
			Result.push_back(InScene.GetRegistry().GetComponent<FNameComponent>(Entity).Name);
		}
		return Result;
	}

	/** A document holding one entity with the given components, for hand-written load tests. */
	static FJson OneEntity(const FJson& Components, const char* Name = "Box")
	{
		FJson Document = {{"Format", FSceneSerializer::FormatName},
						  {"Version", FSceneSerializer::FormatVersion},
						  {"Entities", FJson::array()}};
		Document["Entities"].push_back({{"Name", Name}, {"Components", Components}});
		return Document;
	}

	static bool HasWarningContaining(const FSceneLoadResult& Result, std::string_view Text)
	{
		return std::any_of(Result.Warnings.begin(),
						   Result.Warnings.end(),
						   [Text](const std::string& Warning) { return Warning.find(Text) != std::string::npos; });
	}
};
} // namespace

TEST_CASE_FIXTURE(FSerializerFixture, "Scenes round trip every engine component through JSON text")
{
	const FEntity Player = Scene.CreateEntity("Player");
	FTransformComponent& Transform = Get<FTransformComponent>(Scene, Player);
	Transform.Position = glm::vec3(1.0f, 2.5f, -3.0f);
	Transform.Rotation = glm::angleAxis(0.75f, glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f)));
	Transform.Scale = glm::vec3(2.0f, 0.5f, 1.0f);

	FMeshRendererComponent& Mesh = Add<FMeshRendererComponent>(Player);
	Mesh.MeshId = 3;
	Mesh.BaseColor = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
	Mesh.UVScale = glm::vec2(4.0f, 2.0f);
	Mesh.Metallic = 0.25f;
	Mesh.Roughness = 0.6f;
	Mesh.bCastShadows = false;
	Mesh.RoughnessChannel = ETextureChannel::Green;
	Mesh.AlphaMode = EAlphaMode::Cutout;
	Mesh.bDoubleSided = true;
	FRigidBodyComponent& Body = Add<FRigidBodyComponent>(Player);
	Body.Type = EBodyType::Kinematic;
	Body.Mass = 80.0f;
	Body.bLockRotation = true;
	Body.LinearVelocity = glm::vec3(0.0f, 1.0f, 0.0f);
	FColliderComponent& Collider = Add<FColliderComponent>(Player);
	Collider.Shape = EColliderShape::Capsule;
	Collider.HalfExtents = glm::vec3(0.4f, 0.9f, 0.0f);
	Collider.bIsTrigger = true;
	FAudioSourceComponent& Audio = Add<FAudioSourceComponent>(Player);
	Audio.SoundId = 0;
	Audio.Attenuation = EAudioAttenuation::Linear;
	Audio.bLoop = true;
	Add<FAudioListenerComponent>(Player);

	const FEntity Camera = Scene.CreateEntity("Camera");
	Add<FCameraComponent>(Camera).FovYDegrees = 75.0f;
	const FEntity Sun = Scene.CreateEntity("Sun");
	FDirectionalLightComponent& Light = Add<FDirectionalLightComponent>(Sun);
	Light.Color = glm::vec3(1.0f, 0.9f, 0.8f);
	Light.bCastShadows = false;
	FEnvironmentComponent& Environment = Add<FEnvironmentComponent>(Sun);
	Environment.EnvironmentId = 1;
	Environment.bDrawBackground = false;

	// Creating entities may reallocate component storage, so compare against a copy taken now.
	const FTransformComponent Expected = Get<FTransformComponent>(Scene, Player);

	const FJson Saved = Serializer().SaveScene(Scene);
	CHECK(Saved["Format"] == "PolygonPounderScene");
	CHECK(Saved["Version"] == FSceneSerializer::FormatVersion);
	REQUIRE(Saved["Entities"].size() == 3);
	const FJson& PlayerJson = Saved["Entities"][0];
	CHECK(PlayerJson["Name"] == "Player");
	CHECK_FALSE(PlayerJson.contains("Parent"));
	CHECK(PlayerJson["Components"]["MeshRenderer"]["Mesh"] == "Meshes/Crate.mesh");
	CHECK(PlayerJson["Components"]["MeshRenderer"]["Texture"].is_null());
	CHECK(PlayerJson["Components"]["MeshRenderer"]["CastShadows"] == false);
	CHECK(PlayerJson["Components"]["MeshRenderer"]["MetallicChannel"] == "Red");
	CHECK(PlayerJson["Components"]["MeshRenderer"]["RoughnessChannel"] == "Green");
	CHECK(PlayerJson["Components"]["MeshRenderer"]["AlphaMode"] == "Cutout");
	CHECK(PlayerJson["Components"]["MeshRenderer"]["DoubleSided"] == true);
	CHECK(PlayerJson["Components"]["RigidBody"]["Type"] == "Kinematic");
	CHECK(PlayerJson["Components"]["AudioSource"]["Sound"] == "Sounds/Jump.wav");
	CHECK(PlayerJson["Components"]["AudioListener"].empty());
	const FJson& Rotation = PlayerJson["Components"]["Transform"]["Rotation"];
	REQUIRE(Rotation.size() == 4);
	CHECK(Rotation[0].get<float>() == Expected.Rotation.x);
	CHECK(Rotation[3].get<float>() == Expected.Rotation.w);

	std::string Error;
	const std::optional<FJson> Reparsed = ParseJson(WriteJson(Saved), &Error);
	REQUIRE_MESSAGE(Reparsed.has_value(), Error);

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Reparsed);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Result.Entities.size() == 3);
	CHECK(Assets.NumResolves == 2 + 1);

	// Saving what was loaded reproduces the document exactly: every property survived.
	CHECK(Serializer().SaveScene(Loaded) == Saved);

	const FEntity LoadedPlayer = Loaded.FindEntityByName("Player");
	CHECK(Get<FTransformComponent>(Loaded, LoadedPlayer).Position == Expected.Position);
	CHECK(Get<FTransformComponent>(Loaded, LoadedPlayer).Rotation == Expected.Rotation);
	CHECK(Get<FMeshRendererComponent>(Loaded, LoadedPlayer).MeshId == 3);
	CHECK(Get<FMeshRendererComponent>(Loaded, LoadedPlayer).TextureId == InvalidTextureId);
	CHECK(Get<FRigidBodyComponent>(Loaded, LoadedPlayer).Type == EBodyType::Kinematic);
	CHECK(Get<FColliderComponent>(Loaded, LoadedPlayer).Shape == EColliderShape::Capsule);
	CHECK(Get<FAudioSourceComponent>(Loaded, LoadedPlayer).Attenuation == EAudioAttenuation::Linear);
	CHECK(Loaded.GetRegistry().HasComponent<FAudioListenerComponent>(LoadedPlayer));
	CHECK(Get<FEnvironmentComponent>(Loaded, Loaded.FindEntityByName("Sun")).EnvironmentId == 1);
	CHECK(Get<FCameraComponent>(Loaded, Loaded.FindEntityByName("Camera")).FovYDegrees == 75.0f);
	CHECK_FALSE(Loaded.GetRegistry().HasComponent<FCameraComponent>(LoadedPlayer));
}

TEST_CASE_FIXTURE(FSerializerFixture, "The hierarchy and the order of children survive a round trip")
{
	const FEntity A = Scene.CreateEntity("A");
	const FEntity B = Scene.CreateEntity("B");
	const FEntity C1 = Scene.CreateEntity("C1");
	const FEntity C2 = Scene.CreateEntity("C2");
	const FEntity C3 = Scene.CreateEntity("C3");
	const FEntity G = Scene.CreateEntity("G");
	// Attach out of creation order so child order cannot be confused with creation order.
	REQUIRE(Scene.SetParent(C3, A));
	REQUIRE(Scene.SetParent(C1, A));
	REQUIRE(Scene.SetParent(C2, A));
	REQUIRE(Scene.SetParent(G, C1));
	Get<FTransformComponent>(Scene, G).Position = glm::vec3(0.0f, 7.0f, 0.0f);
	// Raw registry entities are not scene entities and are not saved.
	Scene.GetRegistry().CreateEntity();

	const FJson Saved = Serializer().SaveScene(Scene);
	std::vector<std::string> Order;
	for (const FJson& Entity : Saved["Entities"])
	{
		Order.push_back(Entity["Name"].get<std::string>());
	}
	CHECK(Order == std::vector<std::string>{"A", "C3", "C1", "G", "C2", "B"});

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Names(Loaded, Result.Roots) == std::vector<std::string>{"A", "B"});
	CHECK(Result.Entities.size() == 6);
	const FEntity LoadedA = Loaded.FindEntityByName("A");
	CHECK(Names(Loaded, Loaded.GetChildren(LoadedA)) == std::vector<std::string>{"C3", "C1", "C2"});
	const FEntity LoadedG = Loaded.FindEntityByName("G");
	CHECK(Loaded.GetParent(LoadedG) == Loaded.FindEntityByName("C1"));
	CHECK(glm::vec3(Loaded.GetWorldMatrix(LoadedG)[3]) == glm::vec3(0.0f, 7.0f, 0.0f));
	CHECK(Loaded.GetChildren(Loaded.FindEntityByName("B")).empty());
	(void)B;
	(void)C2;
}

TEST_CASE_FIXTURE(FSerializerFixture, "Saved scenes list roots in creation order and are stable between saves")
{
	const FEntity First = Scene.CreateEntity("First");
	const FEntity Second = Scene.CreateEntity("Second");
	const FEntity Third = Scene.CreateEntity("Third");
	// Removing and re-adding components shuffles the registry's internal order; the file must not change.
	Scene.GetRegistry().RemoveComponent<FHierarchyComponent>(First);
	Scene.GetRegistry().AddComponent<FHierarchyComponent>(First);
	(void)Second;
	(void)Third;

	const std::string Text = WriteJson(Serializer().SaveScene(Scene));
	CHECK(Text == WriteJson(Serializer().SaveScene(Scene)));
	const std::optional<FJson> Parsed = ParseJson(Text);
	REQUIRE(Parsed.has_value());
	CHECK((*Parsed)["Entities"][0]["Name"] == "First");
	CHECK((*Parsed)["Entities"][2]["Name"] == "Third");
}

TEST_CASE_FIXTURE(FSerializerFixture, "Entity references are remapped to the loaded entities")
{
	const FEntity Leader = Scene.CreateEntity("Leader");
	const FEntity Follower = Scene.CreateEntity("Follower");
	FFollowerComponent& Follow = Add<FFollowerComponent>(Follower);
	Follow.Target = Leader;
	Follow.Note = "Stay close";
	Follow.Priority = -4;
	Follow.Flags = 0xFFFFFFFFu;
	const FEntity Loner = Scene.CreateEntity("Loner");
	Add<FFollowerComponent>(Loner);

	const FJson Saved = Serializer().SaveScene(Scene);
	CHECK(Saved["Entities"][1]["Components"]["Follower"]["Target"] == 0);
	CHECK(Saved["Entities"][2]["Components"]["Follower"]["Target"].is_null());

	// Load into a scene that already has entities, so new handles differ from the saved ones.
	FScene Loaded;
	Loaded.CreateEntity("Existing");
	Loaded.CreateEntity("Existing");
	const FSceneLoadResult Result = Serializer().Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	const FFollowerComponent& LoadedFollow = Get<FFollowerComponent>(Loaded, Result.Entities[1]);
	CHECK(LoadedFollow.Target == Result.Entities[0]);
	CHECK(LoadedFollow.Target != Leader);
	CHECK(LoadedFollow.Note == "Stay close");
	CHECK(LoadedFollow.Priority == -4);
	CHECK(LoadedFollow.Flags == 0xFFFFFFFFu);
	CHECK(Get<FFollowerComponent>(Loaded, Result.Entities[2]).Target.IsNull());

	// References that leave the saved subset are cut.
	const FEntity Subset[] = {Follower};
	const FJson Prefab = Serializer().SaveEntities(Scene, Subset);
	CHECK(Prefab["Entities"][0]["Components"]["Follower"]["Target"].is_null());
}

TEST_CASE_FIXTURE(FSerializerFixture, "Saving reports which entity each document id stands for")
{
	// Created out of hierarchy order: Second is a root created before First's child.
	const FEntity First = Scene.CreateEntity("First");
	const FEntity Second = Scene.CreateEntity("Second");
	const FEntity Child = Scene.CreateEntity("Child");
	Scene.SetParent(Child, First);

	FSavedEntities Written;
	const FJson Saved = Serializer().SaveScene(Scene, &Written);
	REQUIRE(Written.Entities.size() == 3);
	CHECK(Written.Entries == Written.Entities);
	for (size_t Index = 0; Index < Written.Entities.size(); ++Index)
	{
		const FJson& Entity = Saved["Entities"][Index];
		CHECK(Entity["Id"].get<int64>() == static_cast<int64>(Index));
		CHECK(Written.References[Index] == std::to_string(Index));
		CHECK(Entity["Name"].get<std::string>() ==
			  Scene.GetRegistry().GetComponent<FNameComponent>(Written.Entities[Index]).Name);
	}
	CHECK(Written.Entities == std::vector<FEntity>{First, Child, Second});

	// Loading creates them in the same order.
	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, Saved);
	REQUIRE(Result.Entities.size() == 3);
	CHECK(Loaded.GetParent(Result.Entities[1]) == Result.Entities[0]);

	const FEntity Subset[] = {Child, Second};
	Serializer().SaveEntities(Scene, Subset, &Written);
	CHECK(Written.Entities == std::vector<FEntity>{Child, Second});
}

TEST_CASE_FIXTURE(FSerializerFixture, "Transient properties are neither saved nor loaded")
{
	const FEntity Entity = Scene.CreateEntity("Debugged");
	Add<FFollowerComponent>(Entity).Debug = glm::vec4(1.0f);
	const FJson Saved = Serializer().SaveScene(Scene);
	CHECK_FALSE(Saved["Entities"][0]["Components"]["Follower"].contains("Debug"));

	FScene Loaded;
	const FSceneLoadResult Result =
		Serializer().Load(Loaded, OneEntity({{"Follower", {{"Debug", {1, 2, 3, 4}}, {"Priority", 2}}}}));
	REQUIRE(Result.bSuccess);
	CHECK(HasWarningContaining(Result, "Follower.Debug is runtime state"));
	const FFollowerComponent& Follow = Get<FFollowerComponent>(Loaded, Result.Entities[0]);
	CHECK(Follow.Debug == glm::vec4(0.0f));
	CHECK(Follow.Priority == 2);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Prefabs save a subtree and instantiate repeatedly under a parent")
{
	const FEntity Tree = Scene.CreateEntity("Tree");
	const FEntity Branch = Scene.CreateEntity("Branch");
	const FEntity Leaf = Scene.CreateEntity("Leaf");
	REQUIRE(Scene.SetParent(Branch, Tree));
	REQUIRE(Scene.SetParent(Leaf, Branch));
	Get<FTransformComponent>(Scene, Branch).Position = glm::vec3(0.0f, 2.0f, 0.0f);
	Add<FFollowerComponent>(Leaf).Target = Tree;
	const FEntity Unrelated = Scene.CreateEntity("Unrelated");
	(void)Unrelated;

	// Listing a descendant, a duplicate or a stale handle does not change what is saved.
	FEntity Stale = Scene.CreateEntity("Stale");
	Scene.DestroyEntity(Stale);
	const FEntity Roots[] = {Leaf, Tree, Tree, Stale, NullEntity};
	const FJson Prefab = Serializer().SaveEntities(Scene, Roots);
	REQUIRE(Prefab["Entities"].size() == 3);
	CHECK(Prefab["Entities"][0]["Name"] == "Tree");
	CHECK_FALSE(Prefab["Entities"][0].contains("Parent"));

	FScene World;
	const FEntity Spawner = World.CreateEntity("Spawner");
	World.GetRegistry().GetComponent<FTransformComponent>(Spawner).Position = glm::vec3(10.0f, 0.0f, 0.0f);
	const FSceneLoadResult First = Serializer().Load(World, Prefab, Spawner);
	const FSceneLoadResult Second = Serializer().Load(World, Prefab, Spawner);
	REQUIRE(First.bSuccess);
	REQUIRE(Second.bSuccess);
	REQUIRE(First.Roots.size() == 1);
	CHECK(First.Roots[0] != Second.Roots[0]);
	CHECK(World.GetChildren(Spawner) == std::vector<FEntity>{First.Roots[0], Second.Roots[0]});
	CHECK(World.GetRegistry().Num() == 7);

	// Each copy's references point inside that copy.
	CHECK(Get<FFollowerComponent>(World, First.Entities[2]).Target == First.Roots[0]);
	CHECK(Get<FFollowerComponent>(World, Second.Entities[2]).Target == Second.Roots[0]);
	// Local transforms are kept, so the copy sits relative to the spawner.
	CHECK(glm::vec3(World.GetWorldMatrix(First.Entities[1])[3]) == glm::vec3(10.0f, 2.0f, 0.0f));

	CHECK(Serializer().SaveEntities(Scene, {})["Entities"].empty());
}

TEST_CASE_FIXTURE(FSerializerFixture, "Without an asset resolver asset ids are saved and loaded as raw numbers")
{
	const FEntity Entity = Scene.CreateEntity("Crate");
	Add<FMeshRendererComponent>(Entity).MeshId = 3;
	const FSceneSerializer Raw(Types);
	const FJson Saved = Raw.SaveScene(Scene);
	CHECK(Saved["Entities"][0]["Components"]["MeshRenderer"]["Mesh"] == 3);
	CHECK(Saved["Entities"][0]["Components"]["MeshRenderer"]["Texture"].is_null());

	FScene Loaded;
	FSceneLoadResult Result = Raw.Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Get<FMeshRendererComponent>(Loaded, Result.Entities[0]).MeshId == 3);

	// Paths cannot be resolved without a resolver.
	Result = Raw.Load(Loaded, OneEntity({{"MeshRenderer", {{"Mesh", "Meshes/Crate.mesh"}}}}));
	REQUIRE(Result.bSuccess);
	CHECK(HasWarningContaining(Result, "no asset resolver"));
	CHECK(Get<FMeshRendererComponent>(Loaded, Result.Entities[0]).MeshId == InvalidMeshId);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Assets without a path save as null and unknown paths load as invalid")
{
	const FEntity Entity = Scene.CreateEntity("Crate");
	Add<FMeshRendererComponent>(Entity).MeshId = 42;
	CHECK(Serializer().SaveScene(Scene)["Entities"][0]["Components"]["MeshRenderer"]["Mesh"].is_null());

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(
		Loaded, OneEntity({{"MeshRenderer", {{"Mesh", "Meshes/Missing.mesh"}, {"Texture", "Textures/Wood.png"}}}}));
	REQUIRE(Result.bSuccess);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(HasWarningContaining(Result, "cannot find Mesh \"Meshes/Missing.mesh\""));
	CHECK(Get<FMeshRendererComponent>(Loaded, Result.Entities[0]).MeshId == InvalidMeshId);
	CHECK(Get<FMeshRendererComponent>(Loaded, Result.Entities[0]).TextureId == 5);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Hand written documents may leave out ids, names, components and properties")
{
	const std::optional<FJson> Document = ParseJson(R"({
		"Format": "PolygonPounderScene", "Version": 1,
		"Entities": [
			// Only what differs from the defaults.
			{ "Name": "Box", "Components": { "RigidBody": { "Mass": 5 }, "Collider": {} } },
			{ "Components": { "Transform": { "Position": [0, 3, 0] } } },
			{ }
		]
	})");
	REQUIRE(Document.has_value());
	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Document);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	REQUIRE(Result.Entities.size() == 3);
	CHECK(Names(Loaded, Result.Entities) == std::vector<std::string>{"Box", "Entity", "Entity"});
	const FRigidBodyComponent& Body = Get<FRigidBodyComponent>(Loaded, Result.Entities[0]);
	CHECK(Body.Mass == 5.0f);
	CHECK(Body.Type == EBodyType::Dynamic);
	CHECK(Get<FColliderComponent>(Loaded, Result.Entities[0]).HalfExtents == glm::vec3(0.5f));
	CHECK(Get<FTransformComponent>(Loaded, Result.Entities[1]).Position == glm::vec3(0.0f, 3.0f, 0.0f));
	CHECK(Get<FTransformComponent>(Loaded, Result.Entities[0]).Scale == glm::vec3(1.0f));

	FScene Empty;
	const FSceneLoadResult Nothing = Serializer().Load(Empty,
													   FJson{{"Format", FSceneSerializer::FormatName},
															 {"Version", FSceneSerializer::FormatVersion},
															 {"Entities", FJson::array()}});
	CHECK(Nothing.bSuccess);
	CHECK(Nothing.Entities.empty());
}

TEST_CASE_FIXTURE(FSerializerFixture, "Bad values are skipped with warnings naming the entity and property")
{
	const std::optional<FJson> Document = ParseJson(R"({
		"Format": "PolygonPounderScene", "Version": 1,
		"Entities": [
			{ "Id": 0, "Name": "Box", "Components": {
				"Jetpack": {},
				"Collider": "round",
				"RigidBody": { "Mass": "heavy", "Type": "Floaty", "LockRotation": 1, "Wings": 2,
				               "LinearVelocity": [1, 2], "GravityScale": null },
				"Transform": { "Rotation": [0, 0, 0, 0], "Scale": [1, "two", 3] },
				"Follower": { "Target": 99, "Priority": 3.5, "Flags": -1, "Note": 7 }
			} },
			{ "Id": 1, "Name": 12, "Parent": 42, "Components": [] }
		]
	})");
	REQUIRE(Document.has_value());
	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Document);
	REQUIRE(Result.bSuccess);

	CHECK(HasWarningContaining(Result, "Entity #0 'Box': unknown component \"Jetpack\""));
	CHECK(HasWarningContaining(Result, "component \"Collider\" must be an object"));
	CHECK(HasWarningContaining(Result, "RigidBody.Mass must be a number"));
	CHECK(HasWarningContaining(Result, "RigidBody.Type must be the name of an entry"));
	CHECK(HasWarningContaining(Result, "RigidBody.LockRotation must be true or false"));
	CHECK(HasWarningContaining(Result, "RigidBody.Wings is not a property"));
	CHECK(HasWarningContaining(Result, "RigidBody.LinearVelocity must be an array of 3 numbers"));
	CHECK(HasWarningContaining(Result, "RigidBody.GravityScale must be a number"));
	CHECK(HasWarningContaining(Result, "Transform.Rotation must be a non-zero quaternion"));
	CHECK(HasWarningContaining(Result, "Transform.Scale must be an array of 3 numbers"));
	CHECK(HasWarningContaining(Result, "Follower.Target must be the Id of an entity"));
	CHECK(HasWarningContaining(Result, "Follower.Priority must be a 32-bit integer"));
	CHECK(HasWarningContaining(Result, "Follower.Flags must be a non-negative 32-bit integer"));
	CHECK(HasWarningContaining(Result, "Follower.Note must be a string"));
	CHECK(HasWarningContaining(Result, "Entity #1: \"Name\" must be a string"));
	CHECK(HasWarningContaining(Result, "\"Parent\" is not the Id of an entity in the document"));
	CHECK(HasWarningContaining(Result, "\"Components\" must be an object"));
	CHECK(Result.Warnings.size() == 17);

	// Everything that was rejected kept its default.
	const FEntity Box = Result.Entities[0];
	const FRigidBodyComponent& Body = Get<FRigidBodyComponent>(Loaded, Box);
	CHECK(Body.Mass == 1.0f);
	CHECK(Body.Type == EBodyType::Dynamic);
	CHECK_FALSE(Body.bLockRotation);
	CHECK(Body.GravityScale == 1.0f);
	CHECK_FALSE(Loaded.GetRegistry().HasComponent<FColliderComponent>(Box));
	CHECK(Get<FTransformComponent>(Loaded, Box).Rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	CHECK(Get<FTransformComponent>(Loaded, Box).Scale == glm::vec3(1.0f));
	const FFollowerComponent& Follow = Get<FFollowerComponent>(Loaded, Box);
	CHECK(Follow.Target.IsNull());
	CHECK(Follow.Priority == 0);
	CHECK(Follow.Note == "None");
	CHECK(Result.Roots.size() == 2);
	CHECK(Names(Loaded, {Result.Entities[1]}) == std::vector<std::string>{"Entity"});
}

TEST_CASE_FIXTURE(FSerializerFixture, "Lenient values: whole floats as integers, enum values, unnormalised rotations")
{
	FScene Loaded;
	const FSceneLoadResult Result =
		Serializer().Load(Loaded,
						  OneEntity({{"Follower", {{"Priority", 4.0f}, {"Flags", 7u}}},
									 {"RigidBody", {{"Type", static_cast<int32>(EBodyType::Static)}}},
									 {"Transform", {{"Rotation", {0, 0, 0, 2}}}}}));
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	const FEntity Entity = Result.Entities[0];
	CHECK(Get<FFollowerComponent>(Loaded, Entity).Priority == 4);
	CHECK(Get<FFollowerComponent>(Loaded, Entity).Flags == 7);
	CHECK(Get<FRigidBodyComponent>(Loaded, Entity).Type == EBodyType::Static);
	CHECK(Get<FTransformComponent>(Loaded, Entity).Rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Non-finite floats are saved as null and keep the default when loaded")
{
	const FEntity Entity = Scene.CreateEntity("Broken");
	Add<FRigidBodyComponent>(Entity).Mass = std::numeric_limits<float>::quiet_NaN();
	Get<FTransformComponent>(Scene, Entity).Position.y = std::numeric_limits<float>::infinity();
	const FJson Saved = Serializer().SaveScene(Scene);
	CHECK(Saved["Entities"][0]["Components"]["RigidBody"]["Mass"].is_null());
	CHECK(Saved["Entities"][0]["Components"]["Transform"]["Position"][1].is_null());

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.size() == 2);
	CHECK(Get<FRigidBodyComponent>(Loaded, Result.Entities[0]).Mass == 1.0f);
	CHECK(Get<FTransformComponent>(Loaded, Result.Entities[0]).Position == glm::vec3(0.0f));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Structurally invalid documents fail without creating any entity")
{
	const FJson Valid = {{"Format", FSceneSerializer::FormatName},
						 {"Version", FSceneSerializer::FormatVersion},
						 {"Entities", FJson::array({FJson::object()})}};

	const auto Expect = [this](const FJson& Document, std::string_view ErrorText)
	{
		FScene Target;
		const FSceneLoadResult Result = Serializer().Load(Target, Document);
		CAPTURE(WriteJson(Document, false));
		CHECK_FALSE(Result.bSuccess);
		CHECK(Result.Error.find(ErrorText) != std::string::npos);
		CHECK(Result.Entities.empty());
		CHECK(Target.GetRegistry().Num() == 0);
	};

	Expect(FJson::array(), "not a JSON object");
	FJson Document = Valid;
	Document.erase("Format");
	Expect(Document, "\"Format\"");
	Document = Valid;
	Document["Format"] = "SomethingElse";
	Expect(Document, "\"Format\"");
	Document = Valid;
	Document["Version"] = FSceneSerializer::FormatVersion + 1;
	Expect(Document, "version " + std::to_string(FSceneSerializer::FormatVersion + 1));
	Document["Version"] = 0;
	Expect(Document, "\"Version\"");
	Document["Version"] = "1";
	Expect(Document, "\"Version\"");
	Document = Valid;
	Document["Entities"] = FJson::object();
	Expect(Document, "\"Entities\"");
	Document = Valid;
	Document["Entities"].push_back(3);
	Expect(Document, "Entity #1 is not an object");
	Document = Valid;
	Document["Entities"] = FJson::array({{{"Id", 4}}, {{"Id", 4}, {"Name", "Twin"}}});
	Expect(Document, "Entity #1 'Twin': Id 4 is used twice");
	Document["Entities"] = FJson::array({{{"Id", "four"}}});
	Expect(Document, "\"Id\" must be an integer");

	FScene Target;
	const FSceneLoadResult Result = Serializer().Load(Target, Valid, FEntity{12, 0});
	CHECK_FALSE(Result.bSuccess);
	CHECK(Result.Error.find("parent") != std::string::npos);
	CHECK(Target.GetRegistry().Num() == 0);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Parent cycles and self parents in a document are reported and ignored")
{
	const std::optional<FJson> Document = ParseJson(R"({
		"Format": "PolygonPounderScene", "Version": 1,
		"Entities": [
			{ "Id": 0, "Name": "A", "Parent": 1 },
			{ "Id": 1, "Name": "B", "Parent": 0 },
			{ "Id": 2, "Name": "Self", "Parent": 2 },
			{ "Id": 3, "Name": "Orphan", "Parent": null }
		]
	})");
	REQUIRE(Document.has_value());
	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Document);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.size() == 2);
	CHECK(HasWarningContaining(Result, "Entity #1 'B': \"Parent\" would create a cycle"));
	CHECK(HasWarningContaining(Result, "Entity #2 'Self': \"Parent\" would create a cycle"));
	CHECK(Names(Loaded, Result.Roots) == std::vector<std::string>{"B", "Self", "Orphan"});
	CHECK(Loaded.GetParent(Result.Entities[0]) == Result.Entities[1]);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Scenes save to and load from files")
{
	const FEntity Entity = Scene.CreateEntity("Saved");
	Add<FRigidBodyComponent>(Entity).Mass = 3.0f;
	const std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_test_scene.scene.json";
	REQUIRE(Serializer().SaveSceneToFile(Scene, Path));

	FScene Loaded;
	FSceneLoadResult Result = Serializer().LoadFromFile(Loaded, Path);
	REQUIRE(Result.bSuccess);
	CHECK(Get<FRigidBodyComponent>(Loaded, Loaded.FindEntityByName("Saved")).Mass == 3.0f);

	{
		std::ofstream File(Path, std::ios::binary | std::ios::trunc);
		File << "{\n  \"Format\": ,\n}";
	}
	Result = Serializer().LoadFromFile(Loaded, Path);
	CHECK_FALSE(Result.bSuccess);
	CHECK(Result.Error.find("line 2") != std::string::npos);

	std::filesystem::remove(Path);
	Result = Serializer().LoadFromFile(Loaded, Path);
	CHECK_FALSE(Result.bSuccess);
	CHECK(Result.Error == "cannot open file");
	CHECK_FALSE(Serializer().SaveSceneToFile(Scene, std::filesystem::temp_directory_path() / "pp_no_dir" / "x.json"));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Script fields of every type round trip with their types, entities and assets")
{
	const FEntity Target = Scene.CreateEntity("Target");
	const FEntity Scripted = Scene.CreateEntity("Scripted");
	FScriptEntry& Script = Add<FScriptComponent>(Scripted).Scripts.emplace_back();
	Script.ClassName = "Game.Turret";
	Script.Fields = {
		{"Armed", FDynamicValue(true)},
		{"Ammo", FDynamicValue(int32(-12))},
		{"Mask", FDynamicValue(uint32(0xFFFFFFFFu))},
		{"Range", FDynamicValue(42.5f)},
		{"Size", FDynamicValue(glm::vec2(1.0f, 2.0f))},
		{"Tint", FDynamicValue(glm::vec3(0.25f, 0.5f, 1.0f))},
		{"Rect", FDynamicValue(glm::vec4(1.0f, 2.0f, 3.0f, 4.0f))},
		{"Aim", FDynamicValue(glm::normalize(glm::quat(0.9f, 0.1f, 0.3f, 0.2f)))},
		{"Label", FDynamicValue(std::string("Tower \"A\""))},
		{"Target", FDynamicValue(Target)},
		{"Nobody", FDynamicValue(NullEntity)},
		{"Model", FDynamicValue(FAssetRef{EAssetType::Mesh, 3})},
		{"Icon", FDynamicValue(FAssetRef{EAssetType::Texture, InvalidAssetId})},
	};

	const FJson Saved = Serializer().SaveScene(Scene);
	const FJson& ScriptJson = Saved["Entities"][1]["Components"]["Script"]["Scripts"][0];
	CHECK(ScriptJson["Class"] == "Game.Turret");
	const FJson& Fields = ScriptJson["Fields"];
	CHECK(Fields["Range"] == FJson({{"Type", "Float"}, {"Value", 42.5f}}));
	CHECK(Fields["Target"] == FJson({{"Type", "Entity"}, {"Value", 0}}));
	CHECK(Fields["Nobody"]["Value"].is_null());
	CHECK(Fields["Model"] == FJson({{"Type", "Asset"}, {"AssetType", "Mesh"}, {"Value", "Meshes/Crate.mesh"}}));
	CHECK(Fields["Icon"]["Value"].is_null());
	CHECK(Fields.size() == Script.Fields.size());

	FScene Loaded;
	Loaded.CreateEntity("Existing");
	std::string Error;
	const std::optional<FJson> Reparsed = ParseJson(WriteJson(Saved), &Error);
	REQUIRE(Reparsed);
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Reparsed);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	const std::vector<FScriptEntry>& LoadedScripts = Get<FScriptComponent>(Loaded, Result.Entities[1]).Scripts;
	REQUIRE(LoadedScripts.size() == 1);
	const FScriptEntry& LoadedScript = LoadedScripts[0];
	CHECK(LoadedScript.ClassName == "Game.Turret");
	REQUIRE(LoadedScript.Fields.size() == Script.Fields.size());
	for (size_t Index = 0; Index < Script.Fields.size(); ++Index)
	{
		CAPTURE(Script.Fields[Index].Name);
		CHECK(LoadedScript.Fields[Index].Name == Script.Fields[Index].Name);
		if (Script.Fields[Index].Name == "Target")
		{
			// Entity fields point at the loaded copy of the target.
			CHECK(LoadedScript.Fields[Index].Value == FDynamicValue(Result.Entities[0]));
			CHECK(LoadedScript.Fields[Index].Value != FDynamicValue(Target));
		}
		else
		{
			CHECK(LoadedScript.Fields[Index].Value == Script.Fields[Index].Value);
		}
	}
}

TEST_CASE_FIXTURE(FSerializerFixture, "An entity's scripts round trip in order, repeated classes included")
{
	const FEntity Entity = Scene.CreateEntity("Busy");
	Add<FScriptComponent>(Entity).Scripts = {
		{"Game.Health", {{"Max", FDynamicValue(int32(100))}}},
		{"Game.Mover", {}},
		{"Game.Health", {{"Max", FDynamicValue(int32(50))}}},
		{"", {}},
	};
	const FJson Saved = Serializer().SaveScene(Scene);
	const FJson& Scripts = Saved["Entities"][0]["Components"]["Script"]["Scripts"];
	REQUIRE(Scripts.size() == 4);
	CHECK(Scripts[1] == FJson({{"Class", "Game.Mover"}, {"Fields", FJson::object()}}));

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	CHECK(Get<FScriptComponent>(Loaded, Result.Entities[0]).Scripts == Get<FScriptComponent>(Scene, Entity).Scripts);
	CHECK(Serializer().SaveScene(Loaded) == Saved);

	// An empty Script component saves and loads as an empty list.
	FScene Empty;
	Empty.GetRegistry().AddComponent<FScriptComponent>(Empty.CreateEntity("Idle"));
	const FJson EmptySaved = Serializer().SaveScene(Empty);
	CHECK(EmptySaved["Entities"][0]["Components"]["Script"] == FJson({{"Scripts", FJson::array()}}));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Script fields referring to entities stay inside each prefab copy")
{
	const FEntity Root = Scene.CreateEntity("Root");
	const FEntity Child = Scene.CreateEntity("Child");
	REQUIRE(Scene.SetParent(Child, Root));
	const FEntity Outside = Scene.CreateEntity("Outside");
	Add<FScriptComponent>(Child).Scripts.push_back(
		{"Game.Pet", {{"Owner", FDynamicValue(Root)}, {"Stranger", FDynamicValue(Outside)}}});

	const FEntity Roots[] = {Root};
	const FJson Prefab = Serializer().SaveEntities(Scene, Roots);
	FScene World;
	const FSceneLoadResult First = Serializer().Load(World, Prefab);
	const FSceneLoadResult Second = Serializer().Load(World, Prefab);
	REQUIRE(First.bSuccess);
	REQUIRE(Second.bSuccess);
	const std::vector<FScriptField>& FirstFields = Get<FScriptComponent>(World, First.Entities[1]).Scripts.at(0).Fields;
	const std::vector<FScriptField>& SecondFields =
		Get<FScriptComponent>(World, Second.Entities[1]).Scripts.at(0).Fields;
	CHECK(FirstFields[0].Value == FDynamicValue(First.Roots[0]));
	CHECK(SecondFields[0].Value == FDynamicValue(Second.Roots[0]));
	// A reference that leaves the prefab is cut, like an entity property's.
	CHECK(FirstFields[1].Value == FDynamicValue(NullEntity));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Malformed script fields are skipped with warnings naming the field")
{
	const FJson Fields = {
		{"Good", {{"Type", "Int32"}, {"Value", 7}}},
		{"NotAnObject", 5},
		{"NoType", {{"Value", 1}}},
		{"UnknownType", {{"Type", "Double"}, {"Value", 1}}},
		{"EnumType", {{"Type", "Enum"}, {"Value", "Box"}}},
		{"NestedScripts", {{"Type", "Scripts"}, {"Value", FJson::array()}}},
		{"NoAssetType", {{"Type", "Asset"}, {"Value", "Meshes/Crate.mesh"}}},
		{"BadAssetType", {{"Type", "Asset"}, {"AssetType", "Model"}, {"Value", "Meshes/Crate.mesh"}}},
		{"NoValue", {{"Type", "Float"}}},
		{"WrongValue", {{"Type", "Vec3"}, {"Value", {1, 2}}}},
		{"OutOfRange", {{"Type", "UInt32"}, {"Value", -1}}},
		{"UnknownEntity", {{"Type", "Entity"}, {"Value", 99}}},
		{"MissingAsset", {{"Type", "Asset"}, {"AssetType", "Sound"}, {"Value", "Sounds/Nope.wav"}}},
		{"Last", {{"Type", "String"}, {"Value", "kept"}}},
	};
	const FJson Scripts = FJson::array({{{"Class", "Game.X"}, {"Fields", Fields}}});
	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, OneEntity({{"Script", {{"Scripts", Scripts}}}}));
	REQUIRE(Result.bSuccess);

	for (const char* Name : {"NotAnObject",
							 "NoType",
							 "UnknownType",
							 "EnumType",
							 "NestedScripts",
							 "NoAssetType",
							 "BadAssetType",
							 "NoValue",
							 "WrongValue",
							 "OutOfRange",
							 "UnknownEntity"})
	{
		CAPTURE(Name);
		CHECK(HasWarningContaining(Result, std::string("Script.Scripts[0].Fields.") + Name + " "));
	}
	CHECK(HasWarningContaining(Result, "Script.Scripts[0].Fields.NoType needs a \"Type\""));
	CHECK(HasWarningContaining(Result,
							   "Script.Scripts[0].Fields.WrongValue needs a \"Value\" that is an array of 3 numbers"));
	// A well formed asset reference that cannot be found keeps its field, empty, with a warning.
	CHECK(HasWarningContaining(Result, "Script.Scripts[0].Fields.MissingAsset: cannot find Sound \"Sounds/Nope.wav\""));

	const FScriptEntry& Script = Get<FScriptComponent>(Loaded, Result.Entities[0]).Scripts.at(0);
	CHECK(Script.ClassName == "Game.X");
	REQUIRE(Script.Fields.size() == 3);
	CHECK(Script.Fields[0] == FScriptField{"Good", FDynamicValue(int32(7))});
	CHECK(Script.Fields[1] ==
		  FScriptField{"MissingAsset", FDynamicValue(FAssetRef{EAssetType::Sound, InvalidAssetId})});
	CHECK(Script.Fields[2] == FScriptField{"Last", FDynamicValue(std::string("kept"))});

	// Fields that are not an object at all keep the script, without saved values.
	const FSceneLoadResult NotObject = Serializer().Load(
		Loaded, OneEntity({{"Script", {{"Scripts", FJson::array({{{"Class", "Game.X"}, {"Fields", {1, 2}}}})}}}}));
	CHECK(HasWarningContaining(NotObject, "Script.Scripts[0].Fields must be an object mapping field names"));
	const std::vector<FScriptEntry>& Kept = Get<FScriptComponent>(Loaded, NotObject.Entities[0]).Scripts;
	REQUIRE(Kept.size() == 1);
	CHECK(Kept[0].ClassName == "Game.X");
	CHECK(Kept[0].Fields.empty());
}

TEST_CASE_FIXTURE(FSerializerFixture, "Malformed script lists and scripts are skipped with warnings")
{
	FScene Loaded;
	const FJson Scripts =
		FJson::array({5, {{"Fields", FJson::object()}}, {{"Class", 3}}, {{"Class", "Game.Kept"}}, FJson::array()});
	const FSceneLoadResult Result = Serializer().Load(Loaded, OneEntity({{"Script", {{"Scripts", Scripts}}}}));
	REQUIRE(Result.bSuccess);
	for (const char* Index : {"[0]", "[1]", "[2]", "[4]"})
	{
		CAPTURE(Index);
		CHECK(HasWarningContaining(Result,
								   std::string("Script.Scripts") + Index +
									   " must be an object with a \"Class\" string; the script was skipped"));
	}
	CHECK(Get<FScriptComponent>(Loaded, Result.Entities[0]).Scripts == std::vector<FScriptEntry>{{"Game.Kept", {}}});

	const FSceneLoadResult NotArray = Serializer().Load(Loaded, OneEntity({{"Script", {{"Scripts", "Game.X"}}}}));
	CHECK(HasWarningContaining(NotArray, "Script.Scripts must be an array of scripts"));
	CHECK(Get<FScriptComponent>(Loaded, NotArray.Entities[0]).Scripts.empty());

	// The version 1 shape in a current document is not migrated: it is reported like any unknown property.
	const FSceneLoadResult OldShape = Serializer().Load(Loaded, OneEntity({{"Script", {{"Class", "Game.X"}}}}));
	CHECK(HasWarningContaining(OldShape, "Script.Class is not a property"));
}

TEST_CASE_FIXTURE(FSerializerFixture, "Version 1 documents load their single script as a list of one")
{
	const char* const Text = R"({
		"Format": "PolygonPounderScene", "Version": 1,
		"Entities": [
			{ "Id": 0, "Name": "Target" },
			{ "Id": 1, "Name": "Turret", "Components": {
				"Script": { "Class": "Game.Turret", "Fields": { "Target": { "Type": "Entity", "Value": 0 } } } } },
			{ "Id": 2, "Name": "Bare", "Components": { "Script": {} } },
			{ "Id": 3, "Name": "Odd", "Components": { "Script": { "Class": "Game.Odd", "Speed": 3 } } }
		]
	})";
	std::string Error;
	const std::optional<FJson> Document = ParseJson(Text, &Error);
	REQUIRE_MESSAGE(Document, Error);

	FScene Loaded;
	const FSceneLoadResult Result = Serializer().Load(Loaded, *Document);
	REQUIRE(Result.bSuccess);
	const std::vector<FScriptEntry>& Turret = Get<FScriptComponent>(Loaded, Result.Entities[1]).Scripts;
	REQUIRE(Turret.size() == 1);
	CHECK(Turret[0].ClassName == "Game.Turret");
	CHECK(Turret[0].Fields == std::vector<FScriptField>{{"Target", FDynamicValue(Result.Entities[0])}});
	CHECK(Get<FScriptComponent>(Loaded, Result.Entities[2]).Scripts.empty());
	CHECK(Get<FScriptComponent>(Loaded, Result.Entities[3]).Scripts == std::vector<FScriptEntry>{{"Game.Odd", {}}});
	// Keys a version 1 Script never had are still reported.
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(HasWarningContaining(Result, "'Odd': Script.Speed is not a property"));

	// Saving writes the current version.
	const FJson Saved = Serializer().SaveScene(Loaded);
	CHECK(Saved["Version"] == FSceneSerializer::FormatVersion);
	CHECK(Saved["Entities"][1]["Components"]["Script"]["Scripts"][0]["Class"] == "Game.Turret");
}
TEST_CASE_FIXTURE(FSerializerFixture,
				  "One entity's components save and load with entity references written by the caller")
{
	const FEntity Leader = Scene.CreateEntity("Leader");
	const FEntity Follower = Scene.CreateEntity("Follower");
	FFollowerComponent& Follow = Add<FFollowerComponent>(Follower);
	Follow.Target = Leader;
	Follow.Note = "Stay close";
	Follow.Debug = glm::vec4(1.0f);
	const auto WriteName = [this](FEntity Entity) { return FJson(Get<FNameComponent>(Scene, Entity).Name); };
	const auto ReadName = [this](const FJson& Value) -> std::optional<FEntity>
	{
		if (!Value.is_string())
		{
			return std::nullopt;
		}
		const FEntity Found = Scene.FindEntityByName(Value.get_ref<const std::string&>());
		return Found.IsNull() ? std::nullopt : std::optional<FEntity>(Found);
	};

	const FJson Saved = Serializer().SaveComponents(Scene, Follower, WriteName);
	CHECK(Saved["Follower"]["Target"] == "Leader");
	CHECK(Saved["Follower"]["Note"] == "Stay close");
	CHECK_FALSE(Saved["Follower"].contains("Debug"));
	CHECK(Saved.contains("Transform"));
	CHECK(Serializer().SaveComponents(Scene, Follower, WriteName, true)["Follower"]["Debug"] == FJson{1, 1, 1, 1});
	Follow.Target = NullEntity;
	CHECK(Serializer().SaveComponents(Scene, Follower, WriteName)["Follower"]["Target"].is_null());

	// Loading sets what the object names, adds missing components, and leaves the rest alone.
	const std::vector<std::string> Warnings = Serializer().LoadComponents(
		Scene,
		Follower,
		FJson{{"Follower", {{"Target", "Leader"}, {"Priority", 7}}}, {"MeshRenderer", {{"Metallic", 0.5}}}},
		ReadName,
		"Follower");
	CHECK(Warnings.empty());
	CHECK(Follow.Target == Leader);
	CHECK(Follow.Priority == 7);
	CHECK(Follow.Note == "Stay close");
	CHECK(Get<FMeshRendererComponent>(Scene, Follower).Metallic == 0.5f);
}

TEST_CASE_FIXTURE(FSerializerFixture, "Loading one entity's components reports what it skipped")
{
	const FEntity Entity = Scene.CreateEntity("Entity");
	Add<FFollowerComponent>(Entity).Note = "Kept";
	const auto ReadNothing = [](const FJson&) -> std::optional<FEntity> { return std::nullopt; };

	const std::vector<std::string> Warnings = Serializer().LoadComponents(
		Scene,
		Entity,
		FJson{{"Follower", {{"Target", "Nobody"}, {"Note", 5}}}, {"Unknown", FJson::object()}},
		ReadNothing,
		"Here");
	REQUIRE(Warnings.size() == 3);
	CHECK(Warnings[0].find("Here: Follower.Target must be") == 0);
	CHECK(Warnings[1].find("Here: Follower.Note must be") == 0);
	CHECK(Warnings[2] == "Here: unknown component \"Unknown\"");
	CHECK(Get<FFollowerComponent>(Scene, Entity).Note == "Kept");

	CHECK(Serializer().LoadComponents(Scene, Entity, FJson::array(), ReadNothing, "Here") ==
		  std::vector<std::string>{"Here: \"Components\" must be an object"});
	CHECK(Serializer().LoadComponents(Scene, FEntity{500, 0}, FJson::object(), ReadNothing, "Gone").size() == 1);
}

TEST_CASE("Single values are saved as scene files write them, and load by the type that is expected")
{
	FTestAssets Assets;
	Assets.Add(EAssetType::Mesh, 4, "Models/Hat.fbx");
	const std::vector<std::pair<FDynamicValue, FJson>> Values = {
		{true, true},
		{int32(-5), -5},
		{uint32(4000000000u), 4000000000u},
		{0.5f, 0.5f},
		{glm::vec2(1.0f, 2.0f), FJson{1.0f, 2.0f}},
		{glm::vec3(1.0f, 2.0f, 3.0f), FJson{1.0f, 2.0f, 3.0f}},
		{glm::vec4(1.0f, 2.0f, 3.0f, 4.0f), FJson{1.0f, 2.0f, 3.0f, 4.0f}},
		{std::string("Text"), "Text"},
		{FAssetRef{EAssetType::Mesh, 4}, "Models/Hat.fbx"},
		{FAssetRef{EAssetType::Mesh, InvalidAssetId}, nullptr}};
	for (const auto& [Value, Json] : Values)
	{
		CAPTURE(WriteJson(Json));
		CHECK(SaveValue(Value, &Assets) == Json);
		// What it held before only says what to expect.
		FDynamicValue Loaded = Value;
		std::visit([](auto& Stored) { Stored = {}; }, Loaded);
		if (FAssetRef* Asset = std::get_if<FAssetRef>(&Loaded))
		{
			Asset->Type = EAssetType::Mesh;
		}
		CHECK(LoadValue(Json, Loaded, &Assets).empty());
		CHECK(Loaded == Value);
	}
	CHECK(SaveValue(FEntity{3, 1}, &Assets).is_null());
	// Without anything that knows their paths, assets are their ids.
	CHECK(SaveValue(FAssetRef{EAssetType::Mesh, 4}, nullptr) == 4);

	FDynamicValue Number = int32(7);
	CHECK(LoadValue("seven", Number, &Assets) == "it must be a 32-bit integer");
	CHECK(Number == FDynamicValue(int32(7)));
	FDynamicValue Asset = FAssetRef{EAssetType::Mesh, 4};
	CHECK(LoadValue("Models/Gone.fbx", Asset, &Assets).find("the asset") == 0);
	CHECK(Asset == FDynamicValue(FAssetRef{EAssetType::Mesh, 4}));
}
