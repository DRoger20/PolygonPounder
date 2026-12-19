#include <doctest/doctest.h>

#include "AnimatedFbx.h"
#include "EmbeddedFbx.h"
#include "LogCapture.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Prefab.h"
#include "Core/PrefabSpawner.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
/** A project folder (inside a throwaway parent folder, for files outside the project), removed on destruction. */
struct FTempProject
{
	std::filesystem::path Outside = std::filesystem::temp_directory_path() / "pp_test_prefab";
	std::filesystem::path Root = Outside / "Project";

	FTempProject()
	{
		std::filesystem::remove_all(Outside);
		std::filesystem::create_directories(Root / "Models");
	}

	~FTempProject()
	{
		std::error_code Error;
		std::filesystem::remove_all(Outside, Error);
	}

	FTempProject(const FTempProject&) = delete;
	FTempProject& operator=(const FTempProject&) = delete;

	void Write(const std::filesystem::path& File, std::string_view Text) const
	{
		std::filesystem::create_directories(File.parent_path());
		std::ofstream Stream(File, std::ios::binary | std::ios::trunc);
		REQUIRE(Stream);
		Stream << Text;
	}
};

/** The document's entity with this Name. */
const FJson& FindEntity(const FJson& Document, std::string_view Name)
{
	for (const FJson& Entity : Document["Entities"])
	{
		if (Entity["Name"].is_string() && Entity["Name"].get<std::string>() == Name)
		{
			return Entity;
		}
	}
	FAIL("no entity is called " << Name);
	return Document;
}

FModelMaterial MakeMaterial(std::string Name, glm::vec4 BaseColor, std::string Texture, float Metallic, float Roughness)
{
	FModelMaterial Material;
	Material.Name = std::move(Name);
	Material.BaseColor = BaseColor;
	Material.BaseColorTexture.File = std::move(Texture);
	Material.Metallic = Metallic;
	Material.Roughness = Roughness;
	return Material;
}

/**
 * A ship: a hull with wood (with every map, and glowing) and paint, a mast on the hull, and a flag node with nothing
 * to draw.
 */
FModelData MakeShip()
{
	FModelData Ship;
	Ship.Nodes = {
		{"Hull", -1, glm::vec3(0.0f, 1.0f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(2.0f)},
		{"Mast", 0, glm::vec3(0.0f, 3.0f, 0.0f), glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f)},
		{"Flag", -1, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(-1.0f, 1.0f, 1.0f)}};
	Ship.Materials = {MakeMaterial("Wood", glm::vec4(0.5f, 0.25f, 0.0f, 1.0f), "Textures/Wood.png", 0.0f, 0.75f),
					  MakeMaterial("", glm::vec4(1.0f, 1.0f, 1.0f, 0.5f), "C:/Art/Paint.png", 1.0f, 0.25f),
					  MakeMaterial("Rope", glm::vec4(1.0f), "Missing/Rope.png", 0.0f, 1.0f)};
	FModelMaterial& Wood = Ship.Materials[0];
	Wood.MetallicTexture.File = "Textures/WoodMetal.png";
	Wood.RoughnessTexture.File = "Textures/WoodRough.png";
	Wood.NormalTexture.File = "Textures/WoodNormal.png";
	Wood.OcclusionTexture.File = "Textures/WoodOcclusion.png";
	Wood.MetallicChannel = ETextureChannel::Blue;
	Wood.RoughnessChannel = ETextureChannel::Green;
	Wood.OcclusionChannel = ETextureChannel::Alpha;
	Wood.EmissiveColor = glm::vec3(1.0f, 0.5f, 0.0f);
	Wood.EmissiveIntensity = 4.0f;
	Wood.EmissiveTexture.File = "Textures/Wood.png";
	Ship.Materials[1].AlphaMode = EAlphaMode::Blend;
	Ship.Materials[1].bDoubleSided = true;
	Ship.Materials[2].AlphaMode = EAlphaMode::Cutout;
	// Paint's maps are not in the project, so they are pointed at where they would be.
	Ship.Materials[1].NormalTexture.File = "C:/Art/PaintNormal.png";
	Ship.Parts = {{"Hull/0", 0, 0, FMeshData()}, {"Hull/1", 0, 1, FMeshData()}, {"Mast", 1, 2, FMeshData()}};
	return Ship;
}

// The panel's left half is red and its right half blue (textured), and the plank is red.
constexpr std::string_view PaintedObj = R"(mtllib Paints.mtl
o Panel
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
v 2 0 0
v 2 1 0
usemtl Red
f 1 2 3 4
usemtl Blue
f 2 5 6 3
o Plank
v 0 0 1
v 1 0 1
v 1 0 2
usemtl Red
f 7 8 9
)";

constexpr std::string_view PaintsMtl = R"(newmtl Red
Kd 1 0 0
newmtl Blue
Kd 0 0 1
map_Kd Blue.png
)";
} // namespace

TEST_CASE("A model's prefab has an entity per node, and its parts' meshes and materials")
{
	std::vector<std::string> Asked;
	const FJson Document =
		MakeModelPrefab(MakeShip(),
						"Models/Ship.fbx",
						[&Asked](std::string_view Reference)
						{
							Asked.emplace_back(Reference);
							return Reference.starts_with("Models/Textures/Wood") || Reference == "Models/Paint.png";
						});
	CHECK(Document["Format"] == "PolygonPounderScene");
	CHECK(Document["Version"] == FSceneSerializer::FormatVersion);
	REQUIRE(Document["Entities"].size() == 6);

	// Parts with entities of their own come right after their node, before its child nodes.
	std::vector<std::string> Order;
	for (const FJson& Entity : Document["Entities"])
	{
		Order.push_back(Entity["Name"].get<std::string>());
	}
	CHECK(Order == std::vector<std::string>{"Ship", "Hull", "Wood", "Hull/1", "Mast", "Flag"});
	const FJson& Root = Document["Entities"][0];
	CHECK(Root["Name"] == "Ship");
	CHECK(Root["Id"] == 0);
	CHECK_FALSE(Root.contains("Parent"));

	// A node with several parts has an entity per part, named after its material, or the part when that has none.
	const FJson& Hull = FindEntity(Document, "Hull");
	CHECK(Hull["Parent"] == 0);
	CHECK(Hull["Components"]["Transform"]["Position"] == FJson::array({0.0f, 1.0f, 0.0f}));
	CHECK(Hull["Components"]["Transform"]["Scale"] == FJson::array({2.0f, 2.0f, 2.0f}));
	CHECK_FALSE(Hull["Components"].contains("MeshRenderer"));
	const FJson& Wood = FindEntity(Document, "Wood");
	CHECK(Wood["Parent"] == Hull["Id"]);
	const FJson& WoodRenderer = Wood["Components"]["MeshRenderer"];
	CHECK(WoodRenderer["Mesh"] == "Models/Ship.fbx#Hull/0");
	CHECK(WoodRenderer["BaseColor"] == FJson::array({0.5f, 0.25f, 0.0f, 1.0f}));
	CHECK(WoodRenderer["Texture"] == "Models/Textures/Wood.png");
	CHECK(WoodRenderer["Metallic"] == 0.0f);
	CHECK(WoodRenderer["Roughness"] == 0.75f);
	CHECK(WoodRenderer["MetallicTexture"] == "Models/Textures/WoodMetal.png");
	CHECK(WoodRenderer["RoughnessTexture"] == "Models/Textures/WoodRough.png");
	CHECK(WoodRenderer["NormalTexture"] == "Models/Textures/WoodNormal.png");
	CHECK(WoodRenderer["OcclusionTexture"] == "Models/Textures/WoodOcclusion.png");
	CHECK(WoodRenderer["MetallicChannel"] == "Blue");
	CHECK(WoodRenderer["RoughnessChannel"] == "Green");
	CHECK(WoodRenderer["OcclusionChannel"] == "Alpha");
	CHECK(WoodRenderer["EmissiveColor"] == FJson::array({1.0f, 0.5f, 0.0f}));
	CHECK(WoodRenderer["EmissiveIntensity"] == 4.0f);
	CHECK(WoodRenderer["EmissiveTexture"] == "Models/Textures/Wood.png");
	CHECK_FALSE(Wood["Components"].contains("Transform"));
	const FJson& Paint = FindEntity(Document, "Hull/1");
	// A path from the artist's machine is not in the project: the file of that name beside the model is used.
	CHECK(Paint["Components"]["MeshRenderer"]["Texture"] == "Models/Paint.png");
	CHECK(Paint["Components"]["MeshRenderer"]["BaseColor"] == FJson::array({1.0f, 1.0f, 1.0f, 0.5f}));
	CHECK(Paint["Components"]["MeshRenderer"]["NormalTexture"] == "Models/PaintNormal.png");
	CHECK(Paint["Components"]["MeshRenderer"]["AlphaMode"] == "Blend");
	CHECK(Paint["Components"]["MeshRenderer"]["DoubleSided"] == true);
	CHECK_FALSE(WoodRenderer.contains("AlphaMode"));
	CHECK_FALSE(WoodRenderer.contains("DoubleSided"));
	// Materials that do not glow and have no maps leave the defaults.
	CHECK_FALSE(Paint["Components"]["MeshRenderer"].contains("EmissiveColor"));
	CHECK_FALSE(Paint["Components"]["MeshRenderer"].contains("EmissiveTexture"));
	CHECK_FALSE(Paint["Components"]["MeshRenderer"].contains("MetallicTexture"));
	CHECK_FALSE(Paint["Components"]["MeshRenderer"].contains("MetallicChannel"));

	// A node with one part draws it itself.
	const FJson& Mast = FindEntity(Document, "Mast");
	CHECK(Mast["Parent"] == Hull["Id"]);
	CHECK(Mast["Components"]["MeshRenderer"]["Mesh"] == "Models/Ship.fbx#Mast");
	// A texture found nowhere keeps the path the model names, so loading the prefab says it is missing.
	CHECK(Mast["Components"]["MeshRenderer"]["Texture"] == "Models/Missing/Rope.png");
	const glm::quat Turn = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(Mast["Components"]["Transform"]["Rotation"] == FJson::array({Turn.x, Turn.y, Turn.z, Turn.w}));
	CHECK(std::find(Asked.begin(), Asked.end(), "Models/Missing/Rope.png") != Asked.end());
	CHECK(std::find(Asked.begin(), Asked.end(), "Models/Rope.png") != Asked.end());

	const FJson& Flag = FindEntity(Document, "Flag");
	CHECK(Flag["Parent"] == 0);
	CHECK(Flag["Components"]["Transform"]["Scale"] == FJson::array({-1.0f, 1.0f, 1.0f}));
	CHECK_FALSE(Flag["Components"].contains("MeshRenderer"));

	// Without materials, parts keep the engine's defaults.
	FModelData Plain = MakeShip();
	Plain.Parts[2].Material = -1;
	const FJson PlainMast = FindEntity(MakeModelPrefab(Plain, "Ship.fbx", [](std::string_view) { return false; }),
									   "Mast")["Components"]["MeshRenderer"];
	CHECK(PlainMast == FJson{{"Mesh", "Ship.fbx#Mast"}});
}

TEST_CASE("A model's prefab loads into a scene without warnings, with its parts as assets")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets("Project");
	uint32 NextId = 10;
	Assets.SetPartLoader(EAssetType::Mesh,
						 [&NextId](const std::filesystem::path&, std::string_view) { return NextId++; });
	Assets.SetLoader(EAssetType::Texture, [&NextId](const std::filesystem::path&) { return NextId++; });
	const FJson Document =
		MakeModelPrefab(MakeShip(), "Models/Ship.fbx", [](std::string_view Reference) { return Reference != ""; });

	FScene Scene;
	const FSceneSerializer Serializer(Types, &Assets);
	const FSceneLoadResult Result = Serializer.Load(Scene, Document);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	REQUIRE(Result.Roots.size() == 1);
	const FEntity Ship = Result.Roots.front();
	REQUIRE(Scene.GetChildren(Ship).size() == 2);
	const FEntity Hull = Scene.GetChildren(Ship)[0];
	REQUIRE(Scene.GetChildren(Hull).size() == 3);
	const FEntity Wood = Scene.GetChildren(Hull)[0];
	const FEntity Mast = Scene.GetChildren(Hull)[2];
	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(Mast).Name == "Mast");
	const FMeshRendererComponent& WoodRenderer = Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Wood);
	CHECK(Assets.GetAssetPath(EAssetType::Mesh, WoodRenderer.MeshId) == "Models/Ship.fbx#Hull/0");
	CHECK(Assets.GetAssetPath(EAssetType::Texture, WoodRenderer.TextureId) == "Models/Textures/Wood.png");
	CHECK(WoodRenderer.Roughness == 0.75f);
	CHECK(WoodRenderer.MetallicChannel == ETextureChannel::Blue);
	CHECK(WoodRenderer.RoughnessChannel == ETextureChannel::Green);
	CHECK(WoodRenderer.OcclusionChannel == ETextureChannel::Alpha);
	CHECK(WoodRenderer.AlphaMode == EAlphaMode::Opaque);
	const FEntity Paint = Scene.GetChildren(Hull)[1];
	CHECK(Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Paint).AlphaMode == EAlphaMode::Blend);
	CHECK(Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Paint).bDoubleSided);
	CHECK(Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Mast).AlphaMode == EAlphaMode::Cutout);
	CHECK(Assets.GetAssetPath(EAssetType::Texture, WoodRenderer.NormalTextureId) == "Models/Textures/WoodNormal.png");
	CHECK(Assets.GetAssetPath(EAssetType::Texture, WoodRenderer.EmissiveTextureId) == "Models/Textures/Wood.png");
	CHECK(WoodRenderer.EmissiveColor == glm::vec3(1.0f, 0.5f, 0.0f));
	CHECK(WoodRenderer.EmissiveIntensity == 4.0f);
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Hull).Scale == glm::vec3(2.0f));
}

TEST_CASE("Prefab documents come from prefab files as they are, and from models inside the project")
{
	FTempProject Project;
	Project.Write(Project.Root / "Models" / "Painted.obj", PaintedObj);
	Project.Write(Project.Root / "Models" / "Paints.mtl", PaintsMtl);
	Project.Write(Project.Root / "Models" / "Blue.png", "not looked at");
	Project.Write(Project.Root / "Prefabs" / "Box.prefab.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Id": 0, "Name": "Box" } ] })");

	const FPrefabDocumentResult Box = LoadPrefabDocument(Project.Root, Project.Root / "Prefabs" / "Box.prefab.json");
	REQUIRE(Box.Document.has_value());
	CHECK((*Box.Document)["Entities"][0]["Name"] == "Box");

	const FPrefabDocumentResult Painted = LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Painted.obj");
	REQUIRE_MESSAGE(Painted.Document.has_value(), Painted.Error);
	CHECK(Painted.Warnings.empty());
	const FJson& Document = *Painted.Document;
	CHECK(FindEntity(Document, "Painted")["Id"] == 0);
	CHECK(FindEntity(Document, "Panel")["Parent"] == 0);
	const FJson& Blue = FindEntity(Document, "Blue")["Components"]["MeshRenderer"];
	CHECK(Blue["Mesh"] == "Models/Painted.obj#Panel/1");
	CHECK(Blue["BaseColor"] == FJson::array({0.0f, 0.0f, 1.0f, 1.0f}));
	CHECK(Blue["Texture"] == "Models/Blue.png");
	const FJson& Plank = FindEntity(Document, "Plank")["Components"]["MeshRenderer"];
	CHECK(Plank["Mesh"] == "Models/Painted.obj#Plank");
	CHECK(Plank["BaseColor"] == FJson::array({1.0f, 0.0f, 0.0f, 1.0f}));
	CHECK_FALSE(Plank.contains("Texture"));

	// A path through ".." names the same file.
	const FPrefabDocumentResult Again =
		LoadPrefabDocument(Project.Root, Project.Root / "Models" / ".." / "Models" / "Painted.obj");
	REQUIRE(Again.Document.has_value());
	CHECK(*Again.Document == Document);
}

TEST_CASE("A model that can move has an AnimationPlayer, and an entity per part that follows the bones")
{
	FTempProject Project;
	Project.Write(Project.Root / "Models" / "Pole.fbx", MakePoleFbx());
	const FPrefabDocumentResult Pole = LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Pole.fbx");
	REQUIRE_MESSAGE(Pole.Document.has_value(), Pole.Error);
	CHECK(Pole.Warnings.empty());
	const FJson& Document = *Pole.Document;
	REQUIRE(Document["Entities"].size() == 3);
	const FJson& Player = FindEntity(Document, "Pole")["Components"]["AnimationPlayer"];
	CHECK(Player["Skeleton"] == "Models/Pole.fbx");
	CHECK(Player["Animation"] == "Models/Pole.fbx#Bend");
	// The root has the file's name, as the skinned part here has too.
	const FJson& Skinned =
		Document["Entities"][2]["Name"] == "Pole" ? Document["Entities"][2] : Document["Entities"][1];
	CHECK(Skinned["Parent"] == 0);
	CHECK(Skinned["Components"]["MeshRenderer"]["Mesh"] == "Models/Pole.fbx#Pole");
	CHECK_FALSE(Skinned["Components"].contains("BoneAttachment"));
	// A part without a skin is carried by its node.
	const FJson& Flag = FindEntity(Document, "Flag");
	CHECK(Flag["Parent"] == 0);
	CHECK(Flag["Components"]["BoneAttachment"]["Bone"] == "Flag");
	CHECK(Flag["Components"]["MeshRenderer"]["Mesh"] == "Models/Pole.fbx#Flag");

	// It loads, plays, and is saved as it was.
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Project.Root);
	uint32 NextId = 10;
	Assets.SetPartLoader(EAssetType::Mesh,
						 [&NextId](const std::filesystem::path&, std::string_view) { return NextId++; });
	FAnimationLibrary Library;
	RegisterAnimationAssets(Assets, Library);
	FScene Scene;
	const FSceneSerializer Serializer(Types, &Assets);
	const FSceneLoadResult Result = Serializer.Load(Scene, Document);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	Library.Update(Scene, 1.0f - 1e-4f);
	const FEntity FlagEntity = Scene.FindEntityByName("Flag");
	// The flag's corner that is 0.2 m out and 0.6 m up from Tip, which lies to +X now.
	const glm::vec3 Corner(Scene.GetWorldMatrix(FlagEntity) * glm::vec4(0.2f, 0.6f, 0.0f, 1.0f));
	CHECK(Corner.x == doctest::Approx(0.6f).epsilon(0.01));
	CHECK(Corner.y == doctest::Approx(0.8f).epsilon(0.01));
	const FJson Saved = Serializer.SaveEntities(Scene, Result.Roots);
	const FJson& SavedPlayer = FindEntity(Saved, "Pole")["Components"]["AnimationPlayer"];
	CHECK(SavedPlayer["Animation"] == "Models/Pole.fbx#Bend");
	CHECK_FALSE(SavedPlayer.contains("Duration"));
	CHECK(FindEntity(Saved, "Flag")["Components"]["BoneAttachment"]["Bone"] == "Flag");
}

TEST_CASE("A model with a skin but no animations stands as its file has it")
{
	const FTestFbxMesh Skinned{"Body",
							   {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
							   {{0, 1, 2, 3}},
							   {{{0, 1.0f}}, {{0, 1.0f}}, {{0, 1.0f}}, {{0, 1.0f}}}};
	FTempProject Project;
	Project.Write(Project.Root / "Body.fbx", FTestFbxWriter::Write({{"Base", -1, glm::vec3(0.0f)}}, {Skinned}, {}));
	const FPrefabDocumentResult Body = LoadPrefabDocument(Project.Root, Project.Root / "Body.fbx");
	REQUIRE_MESSAGE(Body.Document.has_value(), Body.Error);
	const FJson& Player = FindEntity(*Body.Document, "Body")["Components"]["AnimationPlayer"];
	CHECK(Player["Skeleton"] == "Body.fbx");
	CHECK_FALSE(Player.contains("Animation"));
}

TEST_CASE("Textures inside a model are used unless the file is where the model names it")
{
	const std::vector<uint8> Wood = {'w', 'o', 'o', 'd'};
	FTempProject Project;
	const std::filesystem::path File = Project.Root / "Models" / "Board.fbx";
	Project.Write(File,
				  MakeTexturedFbx({{"DiffuseColor", "Wood", "Board.fbm\\Wood.png", Wood},
								   {"NormalMap", "Bumps", "Board.fbm\\Bumps.png", {}},
								   {"EmissiveColor", "Glow #1", "", {'g', 'l', 'o', 'w'}}}));
	const auto LoadBoard = [&]
	{
		const FPrefabDocumentResult Result = LoadPrefabDocument(Project.Root, File);
		REQUIRE_MESSAGE(Result.Document.has_value(), Result.Error);
		CHECK(Result.Warnings.empty());
		for (const FJson& Entity : (*Result.Document)["Entities"])
		{
			if (Entity["Components"].contains("MeshRenderer"))
			{
				return FJson(Entity["Components"]["MeshRenderer"]);
			}
		}
		FAIL("nothing is drawn");
		return FJson();
	};

	// A file that only has the same name is a guess, which the image the model carries beats.
	Project.Write(Project.Root / "Models" / "Wood.png", "another model's");
	const FJson Embedded = LoadBoard();
	CHECK(Embedded["Mesh"] == "Models/Board.fbx#Board");
	CHECK(Embedded["Texture"] == "Models/Board.fbx#Wood.png");
	CHECK(Embedded["EmissiveTexture"] == "Models/Board.fbx#Glow #1");
	CHECK(Embedded["EmissiveColor"] == FJson::array({1.0f, 1.0f, 1.0f}));
	// Images the model only names are still files.
	CHECK(Embedded["NormalTexture"] == "Models/Board.fbm/Bumps.png");

	Project.Write(Project.Root / "Models" / "Board.fbm" / "Wood.png", "edited");
	CHECK(LoadBoard()["Texture"] == "Models/Board.fbm/Wood.png");
}

TEST_CASE("Texture files with a '#' in their name are not picked, since references cannot name them")
{
	FModelData Ship = MakeShip();
	Ship.Textures = {{"Wood#1.png", {1, 2, 3}}};
	Ship.Materials[0].BaseColorTexture = {"Wood#1.png", 0};
	const FJson Document = MakeModelPrefab(Ship, "Ship.fbx", [](std::string_view) { return true; });
	CHECK(FindEntity(Document, "Wood")["Components"]["MeshRenderer"]["Texture"] == "Ship.fbx#Wood#1.png");
}

TEST_CASE("Models outside the project, and files they name outside it, are not read")
{
	FTempProject Project;
	Project.Write(Project.Outside / "Secret.mtl", "newmtl Red\nKd 0 1 0\n");
	Project.Write(Project.Outside / "Outside.obj", PaintedObj);
	Project.Write(Project.Root / "Models" / "Escape.obj",
				  "mtllib ../../Secret.mtl\nusemtl Red\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");

	const FPrefabDocumentResult Escape = LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Escape.obj");
	REQUIRE_MESSAGE(Escape.Document.has_value(), Escape.Error);
	CHECK(Escape.Warnings ==
		  std::vector<std::string>{"Escape.obj: cannot read its material library '../../Secret.mtl'"});
	CHECK(FindEntity(*Escape.Document, "Escape")["Components"].empty());
	const FJson& Escaped = FindEntity(*Escape.Document, "Node")["Components"]["MeshRenderer"];
	CHECK(Escaped["BaseColor"] == FJson::array({1.0f, 1.0f, 1.0f, 1.0f}));

	const FPrefabDocumentResult Outside = LoadPrefabDocument(Project.Root, Project.Outside / "Outside.obj");
	CHECK_FALSE(Outside.Document.has_value());
	CHECK(Outside.Error.find("inside the project") != std::string::npos);
	CHECK_FALSE(LoadPrefabDocument({}, Project.Root / "Models" / "Escape.obj").Document.has_value());

	Project.Write(Project.Root / "Models" / "Odd#Name.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
	const FPrefabDocumentResult Odd = LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Odd#Name.obj");
	CHECK_FALSE(Odd.Document.has_value());
	CHECK(Odd.Error.find("'#'") != std::string::npos);

	const FPrefabDocumentResult Missing = LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Missing.obj");
	CHECK(Missing.Error.find("Cannot read") != std::string::npos);
	Project.Write(Project.Root / "Models" / "Empty.obj", "v 0 0 0\n");
	CHECK(LoadPrefabDocument(Project.Root, Project.Root / "Models" / "Empty.obj").Error ==
		  "'Empty.obj' has no triangles to draw");
	CHECK_FALSE(LoadPrefabDocument(Project.Root, Project.Root / "Prefabs" / "Missing.prefab.json").Error.empty());
}

TEST_CASE("A prefab spawner adds a prefab's entities, root first, and reads each file once")
{
	FTempProject Project;
	const std::filesystem::path File = Project.Root / "Prefabs" / "Tree.prefab.json";
	// Written by hand, with a child first.
	Project.Write(File, R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 1, "Name": "Leaves", "Parent": 0 },
		{ "Id": 0, "Name": "Tree", "Components": { "Transform": { "Position": [1, 2, 3] } } } ] })");
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Project.Root);
	FPrefabSpawner Spawner(Types, Assets, "Game");
	FScene Scene;
	const FEntity Parent = Scene.CreateEntity("Forest");

	std::vector<FEntity> Spawned = Spawner.Spawn(Scene, "Prefabs/Tree.prefab.json", Parent);
	REQUIRE(Spawned.size() == 2);
	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(Spawned[0]).Name == "Tree");
	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(Spawned[1]).Name == "Leaves");
	CHECK(Scene.GetParent(Spawned[0]) == Parent);
	CHECK(Scene.GetParent(Spawned[1]) == Spawned[0]);
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Spawned[0]).Position == glm::vec3(1.0f, 2.0f, 3.0f));

	// The file changed, but what was read is spawned until the spawner forgets it.
	Project.Write(File,
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Id": 0, "Name": "Bush" } ] })");
	Spawned = Spawner.Spawn(Scene, "Prefabs/../Prefabs/Tree.prefab.json");
	REQUIRE(Spawned.size() == 2);
	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(Spawned[0]).Name == "Tree");
	CHECK(Scene.GetParent(Spawned[0]).IsNull());
	Spawner.Clear();
	Spawned = Spawner.Spawn(Scene, "Prefabs/Tree.prefab.json");
	REQUIRE(Spawned.size() == 1);
	CHECK(Scene.GetRegistry().GetComponent<FNameComponent>(Spawned[0]).Name == "Bush");
}

TEST_CASE("A prefab that cannot be spawned is logged in the spawner's category, and adds nothing")
{
	FTempProject Project;
	Project.Write(Project.Root / "Empty.prefab.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })");
	Project.Write(Project.Root / "Broken.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2,
		"Entities": [ { "Id": 0, "Name": "A" }, { "Id": 0, "Name": "B" } ] })");
	Project.Write(Project.Root / "Odd.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2,
		"Entities": [ { "Id": 0, "Name": "Odd", "Components": { "Wobble": {} } } ] })");
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FAssetManager Assets(Project.Root);
	FPrefabSpawner Spawner(Types, Assets, "Game");
	FScene Scene;

	FScopedLogCapture Log;
	CHECK(Spawner.Spawn(Scene, "Missing.prefab.json").empty());
	CHECK(Spawner.Spawn(Scene, "../Outside.prefab.json").empty());
	CHECK(Log.Count("not a path inside the project") == 1);
	CHECK(Spawner.Spawn(Scene, "Empty.prefab.json").empty());
	CHECK(Log.Count("it has no entities") == 1);
	CHECK(Spawner.Spawn(Scene, "Broken.prefab.json").empty());
	CHECK(Log.Messages.size() == 4);
	CHECK(Log.GetErrors().find("Game: Cannot instantiate 'Missing.prefab.json'") != std::string::npos);
	CHECK(Scene.GetRegistry().Num() == 0);

	// Smaller problems are warnings, and the prefab is spawned.
	CHECK(Spawner.Spawn(Scene, "Odd.prefab.json").size() == 1);
	CHECK(Log.Count("Prefab 'Odd.prefab.json'") == 1);
	CHECK(Log.Count("Wobble") == 1);
}
