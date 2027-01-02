#include "../Graphics/GraphicsTestUtils.h"
#include "../AnimatedFbx.h"
#include "../TestChildProcess.h"

#include "Core/BuildConfiguration.h"
#include "Core/Components.h"
#include "Core/ImageIO.h"
#include "Core/PathUtf8.h"
#include "Editor/AgentApi.h"
#include "Editor/Editor.h"

#include "AgentFixture.h"
#include "FakeEditorScripting.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace
{
bool Contains(const std::string& Text, const char* Part)
{
	return Text.find(Part) != std::string::npos;
}

/** Moves every mesh 1 m/s along +X, as physics would move a falling body. */
class FMoveMeshes final : public FSystem
{
public:
	void OnFixedUpdate(FScene& Scene, double FixedDeltaSeconds) override
	{
		Scene.GetRegistry().ForEach<FMeshRendererComponent, FTransformComponent>(
			[FixedDeltaSeconds](FEntity, const FMeshRendererComponent&, FTransformComponent& Transform)
			{ Transform.Position.x += static_cast<float>(FixedDeltaSeconds); });
	}
};
} // namespace

TEST_CASE("Entity references name entities by handle or by a path of names")
{
	FScene Scene;
	const FEntity Board = Scene.CreateEntity("Board");
	const FEntity Row = Scene.CreateEntity("Row 2");
	const FEntity Cell = Scene.CreateEntity("Cell");
	const FEntity SecondBoard = Scene.CreateEntity("Board");
	Scene.SetParent(Row, Board);
	Scene.SetParent(Cell, Row);
	std::string Error;

	CHECK(FAgentApi::MakeEntityReference(Cell) == "#2.0");
	CHECK(FAgentApi::GetEntityPath(Scene, Cell) == "Board/Row 2/Cell");
	CHECK(FAgentApi::FindEntity(Scene, FJson("#2.0"), Error) == Cell);
	CHECK(FAgentApi::FindEntity(Scene, FJson("Board/Row 2/Cell"), Error) == Cell);
	// The first entity of each name: the first Board, created first.
	CHECK(FAgentApi::FindEntity(Scene, FJson("Board"), Error) == Board);
	CHECK(FAgentApi::FindEntity(Scene, FJson(FAgentApi::MakeEntityReference(SecondBoard)), Error) == SecondBoard);

	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson("Board/Row 3"), Error).has_value());
	CHECK(Error == "no entity is called \"Row 3\" under \"Board\"");
	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson("Cell"), Error).has_value());
	CHECK(Error == "no entity is called \"Cell\" at the root");
	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson("Board//Cell"), Error).has_value());
	CHECK(Contains(Error, "no empty names"));
	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson(""), Error).has_value());
	for (const char* Bad : {"#", "#2", "#2.", "#.0", "#x.0", "#2.0.1", "#-1.0"})
	{
		CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson(Bad), Error).has_value());
		CHECK(Contains(Error, "is not an entity reference"));
	}
	Scene.DestroyEntity(Cell);
	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson("#2.0"), Error).has_value());
	CHECK(Contains(Error, "no entity is #2.0"));
	CHECK_FALSE(FAgentApi::FindEntity(Scene, FJson(5), Error).has_value());
}

TEST_CASE("Agent requests are checked, answered with their Id, and Help lists every command")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FAgentApi& Api = *Fixture.Api;

	CHECK(Api.Execute(FJson::array())["Error"] == "A request must be a JSON object with a \"Command\"");
	CHECK(Contains(Api.Execute(FJson{{"Args", FJson::object()}})["Error"].get<std::string>(), "needs a \"Command\""));
	const FJson Unknown = Api.Execute(FJson{{"Command", "Fly"}, {"Id", 7}});
	CHECK(Unknown["Ok"] == false);
	CHECK(Unknown["Id"] == 7);
	CHECK(Unknown["Error"] == "Unknown command \"Fly\"; Help lists the commands");
	CHECK(Api.Execute(FJson{{"Command", "GetScene"}, {"Args", 3}})["Error"] == "\"Args\" must be an object");

	// Args may be left out; unknown arguments are reported, not fatal.
	const FJson Scene = Api.Execute(FJson{{"Command", "GetScene"}, {"Id", "first"}});
	CHECK(Scene["Ok"] == true);
	CHECK(Scene["Id"] == "first");
	CHECK(Scene["Command"] == "GetScene");
	const FJson Extra = Fixture.Run("GetScene", FJson{{"Colour", "Blue"}});
	CHECK(Extra["Ok"] == true);
	CHECK(Extra["Warnings"][0] == "Unknown argument \"Colour\" was ignored");

	const FJson Help = Fixture.Ok("Help");
	CHECK(Help["Commands"].size() == Api.GetCommands().size());
	for (const FJson& Command : Help["Commands"])
	{
		CHECK(Command["Arguments"]["type"] == "object");
		CHECK_FALSE(Command["Description"].get<std::string>().empty());
	}
	CHECK(Help.contains("EntityReferences"));

	const FJson Types = Fixture.Ok("ListComponentTypes")["ComponentTypes"];
	const auto Collider =
		std::find_if(Types.begin(), Types.end(), [](const FJson& Type) { return Type["Name"] == "Collider"; });
	REQUIRE(Collider != Types.end());
	CHECK((*Collider)["Properties"][0]["Name"] == "Shape");
	CHECK((*Collider)["Properties"][0]["Type"] == "Enum");
	CHECK((*Collider)["Properties"][0]["Values"].size() >= 3);
	CHECK_FALSE((*Collider)["Properties"][0].contains("Bits"));
	const FJson& Properties = (*Collider)["Properties"];
	const auto Layers = std::find_if(
		Properties.begin(), Properties.end(), [](const FJson& Property) { return Property["Name"] == "Layers"; });
	REQUIRE(Layers != Properties.end());
	CHECK((*Layers)["Type"] == "UInt32");
	CHECK((*Layers)["Bits"] == true);
}

TEST_CASE("Agents build and edit a scene, each edit one undo step")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);

	const FJson Board = Fixture.Ok("CreateEntity", FJson{{"Name", "Board"}});
	CHECK(Board["Path"] == "Board");
	const FJson Ball =
		Fixture.Ok("CreateEntity",
				   FJson{{"Name", "Ball"},
						 {"Parent", "Board"},
						 {"Components",
						  {{"Transform", {{"Position", {1, 2, 3}}}},
						   {"MeshRenderer", {{"Mesh", "builtin:Sphere"}, {"BaseColor", {1, 0, 0, 1}}}},
						   {"Script",
							{{"Scripts",
							  {{{"Class", "Game.Follow"},
								{"Fields", {{"Target", {{"Type", "Entity"}, {"Value", "Board"}}}}}}}}}}}}});
	CHECK(Ball["Path"] == "Board/Ball");
	const std::string BallRef = Ball["Entity"].get<std::string>();

	const FJson Described = Fixture.Ok("GetEntity", FJson{{"Entity", "Board/Ball"}});
	CHECK(Described["Entity"] == BallRef);
	CHECK(Described["Parent"] == Board["Entity"]);
	CHECK(Described["Components"]["Transform"]["Position"] == FJson{1, 2, 3});
	CHECK(Described["Components"]["MeshRenderer"]["Mesh"] == "builtin:Sphere");
	// Entity values come back as handles.
	CHECK(Described["Components"]["Script"]["Scripts"][0]["Fields"]["Target"]["Value"] == Board["Entity"]);

	const FJson Tree = Fixture.Ok("GetScene");
	REQUIRE(Tree["Entities"].size() == 1);
	CHECK(Tree["Entities"][0]["Children"][0]["Name"] == "Ball");
	CHECK(Tree["Entities"][0]["Children"][0]["Components"] == FJson{"Transform", "MeshRenderer", "Script"});
	CHECK(Tree["Modified"] == true);
	CHECK(Tree["Selection"] == BallRef);

	// Values that cannot be used are skipped with warnings; the rest is set.
	const FJson Set = Fixture.Run(
		"SetComponents",
		FJson{{"Entity", BallRef},
			  {"Components",
			   {{"MeshRenderer", {{"Metallic", 0.5}, {"Roughness", "shiny"}}}, {"Collider", {{"Shape", "Sphere"}}}}}});
	CHECK(Set["Ok"] == true);
	REQUIRE(Set["Warnings"].size() == 1);
	CHECK(Contains(Set["Warnings"][0].get<std::string>(), "MeshRenderer.Roughness"));
	FRegistry& Registry = Fixture.Scene().GetRegistry();
	const FEntity BallEntity = Fixture.Scene().FindEntityByName("Ball");
	CHECK(Registry.GetComponent<FMeshRendererComponent>(BallEntity).Metallic == 0.5f);
	CHECK(Registry.HasComponent<FColliderComponent>(BallEntity));
	const FJson BadRef =
		Fixture.Run("SetComponents",
					FJson{{"Entity", BallRef},
						  {"Components",
						   {{"Script",
							 {{"Scripts",
							   {{{"Class", "Game.Follow"},
								 {"Fields", {{"Target", {{"Type", "Entity"}, {"Value", "Nowhere"}}}}}}}}}}}}});
	CHECK(Contains(WriteJson(BadRef["Warnings"]), "no entity is called \\\"Nowhere\\\""));

	CHECK(Contains(Fixture.Error("RemoveComponent", FJson{{"Entity", BallRef}, {"Component", "Transform"}}), "keeps"));
	CHECK(Contains(Fixture.Error("RemoveComponent", FJson{{"Entity", BallRef}, {"Component", "Wings"}}), "Wings"));
	Fixture.Ok("RemoveComponent", FJson{{"Entity", BallRef}, {"Component", "Collider"}});
	CHECK_FALSE(Registry.HasComponent<FColliderComponent>(BallEntity));
	CHECK(Fixture.Ok("RenameEntity", FJson{{"Entity", BallRef}, {"Name", "Puck"}})["Path"] == "Board/Puck");
	CHECK(Contains(Fixture.Error("SetParent", FJson{{"Entity", "Board"}, {"Parent", "Board/Puck"}}), "descendant"));
	CHECK(Fixture.Ok("SetParent", FJson{{"Entity", "Board/Puck"}})["Path"] == "Puck");
	const FJson Copy = Fixture.Ok("DuplicateEntity", FJson{{"Entity", "Puck"}});
	CHECK(Copy["Entity"] != BallRef);
	Fixture.Ok("DestroyEntity", FJson{{"Entity", Copy["Entity"]}});
	Fixture.Ok("Select", FJson{{"Entity", nullptr}});
	CHECK(Fixture.Editor->GetSession().GetSelection().IsNull());
	CHECK(Contains(Fixture.Error("GetEntity", FJson{{"Entity", "Nobody"}}), "\"Entity\": no entity is called"));
	CHECK(Contains(Fixture.Error("RenameEntity", FJson{{"Entity", "Puck"}}), "\"Name\" is required"));

	const FJson Prefab =
		Fixture.Run("InstantiatePrefab", FJson{{"Path", "Prefabs/Crate.prefab.json"}, {"Parent", "Board"}});
	CHECK(Prefab["Ok"] == true);
	CHECK(Contains(WriteJson(Prefab["Warnings"]), "NoSuchThing"));
	CHECK(Contains(Fixture.Error("InstantiatePrefab", FJson{{"Path", "Prefabs/None.json"}}), "Cannot instantiate"));

	// Every editing command was one step: undo them back to the empty scene.
	CHECK(Fixture.Ok("Undo")["Undone"] == "InstantiatePrefab");
	CHECK(Fixture.Ok("Undo")["Undone"] == "DestroyEntity");
	int32 Undone = 2;
	while (Fixture.Run("Undo")["Ok"] == true)
	{
		++Undone;
	}
	CHECK(Undone == 10);
	CHECK(Fixture.Scene().GetRegistry().Num() == 0);
	CHECK(Fixture.Ok("Redo")["Redone"] == "CreateEntity");
}

TEST_CASE("Agents select one entity, several or none")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	const FJson A = Fixture.Ok("CreateEntity", FJson{{"Name", "A"}})["Entity"];
	const FJson B = Fixture.Ok("CreateEntity", FJson{{"Name", "B"}})["Entity"];
	CHECK(Fixture.Ok("GetScene")["SelectedEntities"] == FJson::array({B}));

	Fixture.Ok("Select", FJson{{"Entities", {"B", A}}});
	FJson Scene = Fixture.Ok("GetScene");
	CHECK(Scene["Selection"] == A);
	CHECK(Scene["SelectedEntities"] == FJson::array({B, A}));

	// A list with an entity that is not there, or no list at all, changes nothing.
	CHECK(Contains(Fixture.Run("Select", FJson{{"Entities", {"A", "C"}}})["Error"].get<std::string>(), "\"Entities\""));
	CHECK(Fixture.Run("Select", FJson{{"Entities", "A"}})["Ok"] == false);
	CHECK(Fixture.Run("Select", FJson{{"Entity", "A"}, {"Entities", {"B"}}})["Ok"] == false);
	CHECK(Fixture.Ok("GetScene")["SelectedEntities"] == FJson::array({B, A}));

	Fixture.Ok("Select", FJson{{"Entity", "B"}});
	CHECK(Fixture.Ok("GetScene")["SelectedEntities"] == FJson::array({B}));
	Fixture.Ok("Select");
	Scene = Fixture.Ok("GetScene");
	CHECK(Scene["Selection"].is_null());
	CHECK(Scene["SelectedEntities"].empty());
}

TEST_CASE("Agents save entities as prefabs and make instances of them")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateEntity",
			   FJson{{"Name", "Lamp"},
					 {"Components",
					  {{"Transform", {{"Position", {3.0f, 2.0f, 1.0f}}}}, {"PointLight", {{"Intensity", 12.0f}}}}}});
	Fixture.Ok("CreateEntity", FJson{{"Name", "Bulb"}, {"Parent", "Lamp"}});
	const FJson Saved =
		Fixture.Ok("SavePrefab", FJson{{"Entity", "Lamp"}, {"Path", "Prefabs/Lights/Lamp.prefab.json"}});
	CHECK(Contains(Saved["File"].get<std::string>(), "Lamp.prefab.json"));
	CHECK(std::filesystem::exists(Fixture.Project / "Prefabs" / "Lights" / "Lamp.prefab.json"));
	// It is an instance of it now.
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", Saved["Entity"]}})["Prefab"]["File"] ==
		  "Prefabs/Lights/Lamp.prefab.json");
	CHECK(Fixture.Ok("Undo")["Undone"] == "SavePrefab");
	CHECK_FALSE(Fixture.Ok("GetEntity", FJson{{"Entity", "Lamp"}}).contains("Prefab"));
	Fixture.Ok("Redo");

	const FJson Copy = Fixture.Ok("InstantiatePrefab", FJson{{"Path", "Prefabs/Lights/Lamp.prefab.json"}});
	const FJson Entity = Fixture.Ok("GetEntity", FJson{{"Entity", Copy["Entity"]}});
	CHECK(Entity["Components"]["Transform"]["Position"] == FJson::array({0.0f, 2.0f, 0.0f}));
	CHECK(Entity["Components"]["PointLight"]["Intensity"] == 12.0f);
	CHECK(Entity["Children"].size() == 1);

	CHECK(Contains(Fixture.Error("SavePrefab", FJson{{"Entity", "Lamp"}}), "\"Path\" is required"));
	CHECK(Contains(Fixture.Error("SavePrefab", FJson{{"Path", "Prefabs/A.prefab.json"}}), "\"Entity\""));
	CHECK(Contains(
		Fixture.Error("SavePrefab", FJson{{"Entity", "Lamp/Bulb"}, {"Path", "Prefabs/Crate.prefab.json/Bulb.json"}}),
		"cannot be written"));
	Fixture.Ok("Play");
	CHECK(Contains(Fixture.Error("SavePrefab", FJson{{"Entity", "Lamp"}, {"Path", "Prefabs/A.prefab.json"}}),
				   "Stop playing"));
}

TEST_CASE("Agents change a prefab through an instance, and take changes of an instance back")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	const std::string File = "Prefabs/Lamp.prefab.json";
	Fixture.Ok("CreateEntity", FJson{{"Name", "Lamp"}, {"Components", {{"PointLight", {{"Intensity", 12.0f}}}}}});
	Fixture.Ok("SavePrefab", FJson{{"Entity", "Lamp"}, {"Path", File}});
	const FJson Second = Fixture.Ok("InstantiatePrefab", FJson{{"Path", File}})["Entity"];
	const FJson Plain = Fixture.Ok("InstantiatePrefab", FJson{{"Path", File}, {"Linked", false}})["Entity"];
	CHECK_FALSE(Fixture.Ok("GetEntity", FJson{{"Entity", Plain}}).contains("Prefab"));
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", Second}})["Prefab"]["Changes"].empty());
	const auto GetIntensity = [&Fixture](const FJson& Entity)
	{
		return Fixture.Ok("GetEntity", FJson{{"Entity", Entity}})["Components"]["PointLight"]["Intensity"].get<float>();
	};
	const auto SetLight = [&Fixture](const FJson& Entity, const char* Property, const FJson& Value)
	{
		FJson Light = FJson::object();
		Light[Property] = Value;
		FJson Components = FJson::object();
		Components["PointLight"] = Light;
		Fixture.Ok("SetComponents", FJson{{"Entity", Entity}, {"Components", Components}});
	};

	SetLight(Second, "Intensity", 20.0f);
	SetLight(Second, "CastShadows", false);
	const FJson Changes = Fixture.Ok("GetEntity", FJson{{"Entity", Second}})["Prefab"]["Changes"];
	CHECK(Changes["Components"]["PointLight"] == FJson{{"Intensity", 20.0f}, {"CastShadows", false}});
	Fixture.Ok("RevertPrefab", FJson{{"Entity", Second}, {"Component", "PointLight"}, {"Property", "Intensity"}});
	CHECK(GetIntensity(Second) == 12.0f);
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", Second}})["Prefab"]["Changes"]["Components"]["PointLight"].size() ==
		  1);
	FJson Reverted = Fixture.Ok("RevertPrefab", FJson{{"Entity", Second}})["Entity"];
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", Reverted}})["Prefab"]["Changes"].empty());

	SetLight(Reverted, "Intensity", 30.0f);
	const FJson Applied = Fixture.Ok("ApplyPrefab", FJson{{"Entity", Reverted}});
	CHECK(Applied["Prefab"] == File);
	const FJson Roots = Fixture.Ok("GetScene")["Entities"];
	std::vector<float> Intensities;
	for (const FJson& Root : Roots)
	{
		if (Root["Name"] == "Lamp")
		{
			Intensities.push_back(GetIntensity(Root["Entity"]));
		}
	}
	CHECK(Intensities == std::vector<float>{30.0f, 30.0f, 12.0f});
	CHECK(Fixture.Ok("Undo")["Undone"] == "ApplyPrefab");
	Fixture.Ok("Redo");

	FJson Instance;
	const FJson After = Fixture.Ok("GetScene");
	for (const FJson& Root : After["Entities"])
	{
		if (Root.contains("Prefab"))
		{
			Instance = Root["Entity"];
		}
	}
	CHECK(Contains(Fixture.Error("RevertPrefab", FJson{{"Entity", Instance}, {"Property", "Intensity"}}),
				   "needs a \"Component\""));
	CHECK(Contains(Fixture.Error("RevertPrefab", FJson{{"Entity", Instance}, {"Component", "Nothing"}}),
				   "no such component"));
	Fixture.Ok("BreakPrefabLink", FJson{{"Entity", Instance}});
	for (const char* Command : {"ApplyPrefab", "RevertPrefab", "BreakPrefabLink"})
	{
		CHECK(Contains(Fixture.Error(Command, FJson{{"Entity", Instance}}), "no instance"));
	}
}

TEST_CASE("Agents instantiate model files as an entity per node, with their parts' meshes and materials")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	std::filesystem::create_directories(Fixture.Project / "Models");
	// A sign: a board painted half red and half blue, on a red post. Its materials are in Sign.mtl.
	std::ofstream(Fixture.Project / "Models" / "Sign.obj")
		<< "o Board\nv 0 1 0\nv 1 1 0\nv 1 2 0\nv 2 1 0\nv 2 2 0\n"
		   "usemtl Red\nf 1 2 3\nusemtl Blue\nf 2 4 5 3\n"
		   "o Post\nv 0 0 0\nv 0.1 0 0\nv 0 1 0\nusemtl Red\nf 6 7 8\n";
	std::ofstream(Fixture.Project / "Models" / "Sign.mtl") << "newmtl Red\nKd 1 0 0\nnewmtl Blue\nKd 0 0 1\n";

	const FJson Response = Fixture.Run("InstantiatePrefab", FJson{{"Path", "Models/Sign.obj"}});
	INFO(WriteJson(Response));
	REQUIRE(Response["Ok"] == true);
	CHECK_FALSE(Response.contains("Warnings"));
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", Response["Result"]["Entity"]}})["Path"] == "Sign");
	const FJson Blue = Fixture.Ok("GetEntity", FJson{{"Entity", "Sign/Board/Blue"}})["Components"]["MeshRenderer"];
	// The mesh is written as its reference only when it loaded.
	CHECK(Blue["Mesh"] == "Models/Sign.obj#Board/1");
	CHECK(Blue["BaseColor"] == FJson::array({0.0f, 0.0f, 1.0f, 1.0f}));
	const FJson Post = Fixture.Ok("GetEntity", FJson{{"Entity", "Sign/Post"}})["Components"];
	CHECK(Post["MeshRenderer"]["Mesh"] == "Models/Sign.obj#Post");
	CHECK(Post["MeshRenderer"]["BaseColor"] == FJson::array({1.0f, 0.0f, 0.0f, 1.0f}));
	CHECK(Post["Transform"]["Position"] == FJson::array({0.0f, 0.0f, 0.0f}));

	// Scenes keep the parts as references.
	Fixture.Ok("SaveScene", FJson{{"Path", "Scenes/Sign.scene.json"}});
	std::ifstream Saved(Fixture.Project / "Scenes" / "Sign.scene.json");
	const std::string SavedText{std::istreambuf_iterator<char>(Saved), std::istreambuf_iterator<char>()};
	CHECK(Contains(SavedText, "\"Models/Sign.obj#Board/0\""));
	CHECK(Contains(SavedText, "\"Models/Sign.obj#Post\""));

	CHECK(Contains(Fixture.Error("InstantiatePrefab", FJson{{"Path", "../Outside.obj"}}), "inside the project"));
	CHECK(Contains(Fixture.Error("InstantiatePrefab", FJson{{"Path", "Models/None.obj"}}), "Cannot read"));
	CHECK(Fixture.Ok("Undo")["Undone"] == "InstantiatePrefab");
	CHECK(Fixture.Run("GetEntity", FJson{{"Entity", "Sign"}})["Ok"] == false);
}

TEST_CASE("Agents see what is in a model file, and put one that can move in the scene")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	std::filesystem::create_directories(Fixture.Project / "Models");
	std::ofstream(Fixture.Project / "Models" / "Pole.fbx", std::ios::binary) << MakePoleFbx();
	std::ofstream(Fixture.Project / "Models" / "Bad.fbx") << "no model";
	std::ofstream(Fixture.Project / "Models" / "One.obj") << "o One\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";

	const FJson Pole = Fixture.Ok("DescribeModel", FJson{{"Path", "Models/Pole.fbx"}});
	INFO(WriteJson(Pole));
	REQUIRE(Pole["Meshes"].size() == 2);
	CHECK(std::ranges::count(Pole["Meshes"], FJson{{"Mesh", "Models/Pole.fbx#Pole"}, {"Skinned", true}}) == 1);
	CHECK(std::ranges::count(Pole["Meshes"], FJson{{"Mesh", "Models/Pole.fbx#Flag"}, {"Skinned", false}}) == 1);
	REQUIRE(Pole["Animations"].size() == 2);
	CHECK(Pole["Animations"][1]["Animation"] == "Models/Pole.fbx#Slide");
	CHECK(Pole["Animations"][1]["Seconds"].get<float>() == doctest::Approx(1.0f));
	CHECK(std::ranges::count(Pole["Bones"], FJson("Tip")) == 1);
	CHECK(Pole["Textures"].empty());
	const FJson One = Fixture.Ok("DescribeModel", FJson{{"Path", "Models/One.obj"}});
	CHECK(One["Meshes"] == FJson::array({{{"Mesh", "Models/One.obj#One"}, {"Skinned", false}}}));
	CHECK(One["Animations"].empty());
	CHECK_FALSE(Pole["Animations"][1].contains("Events"));
	CHECK(Contains(Fixture.Error("DescribeModel", FJson{{"Path", "../Pole.fbx"}}), "inside the project"));

	// Events of an animation, which the one that is loaded gets at once.
	const FJson Events = FJson::array({{{"Time", 0.25f}, {"Name", "Creak"}}, {{"Time", 9.0f}, {"Name", "Late"}}});
	const FJson Set =
		Fixture.Run("SetAnimationEvents", FJson{{"Animation", "Models/Pole.fbx#Slide"}, {"Events", Events}});
	CHECK(Set["Ok"] == true);
	REQUIRE(Set["Warnings"].size() == 1);
	CHECK(Contains(Set["Warnings"][0].get<std::string>(), "\"Late\" is after"));
	CHECK(Fixture.Ok("DescribeModel", FJson{{"Path", "Models/Pole.fbx"}})["Animations"][1]["Events"] == Events);
	const FAnimationClip* Slide = Fixture.Editor->GetAnimations().FindAnimation(
		Fixture.Editor->GetAssets().Find(EAssetType::Animation, "Models/Pole.fbx#Slide"));
	REQUIRE(Slide != nullptr);
	CHECK(Slide->Events.size() == 2);
	const auto GetEventsError = [&Fixture](const char* Animation, FJson List)
	{ return Fixture.Error("SetAnimationEvents", FJson{{"Animation", Animation}, {"Events", std::move(List)}}); };
	CHECK(Contains(GetEventsError("Models/Pole.fbx#Nod", FJson::array()), "no animation"));
	CHECK(Contains(GetEventsError("Models/Pole.fbx#Slide", 3), "must be a list"));
	CHECK(Contains(GetEventsError("Models/Pole.fbx#Slide", FJson::array({{{"Time", 1}}})), "needs a Name"));
	CHECK(Contains(Fixture.Error("DescribeModel", FJson{{"Path", "Prefabs/Crate.prefab.json"}}), "model file"));
	CHECK(Contains(Fixture.Error("DescribeModel", FJson{{"Path", "Models/Bad.fbx"}}), "Cannot read"));
	CHECK(Contains(Fixture.Error("DescribeModel", FJson{{"Path", "Models/None.fbx"}}), "Cannot read"));

	// The editor shows the pose at the player's position without playing, and what is attached goes along.
	Fixture.Ok("InstantiatePrefab", FJson{{"Path", "Models/Pole.fbx"}});
	const auto GetFlag = [&Fixture]
	{
		Fixture.Ok("GetEntity", FJson{{"Entity", "Pole/Flag"}});
		return glm::vec3(Fixture.Scene().GetWorldMatrix(Fixture.Scene().FindEntityByName("Flag"))[3]);
	};
	const glm::vec3 Before = GetFlag();
	Fixture.Ok(
		"SetComponents",
		FJson{{"Entity", "Pole"},
			  {"Components", {{"AnimationPlayer", {{"Animation", "Models/Pole.fbx#Slide"}, {"Position", 0.5f}}}}}});
	const glm::vec3 After = GetFlag();
	CHECK(After.x == doctest::Approx(Before.x + 1.0f).epsilon(0.01));
	CHECK(After.y == doctest::Approx(Before.y).epsilon(0.01));
}

TEST_CASE("Agents save, open and replace scenes, and unsaved changes are not lost by accident")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateEntity", FJson{{"Name", "Keep"}});
	CHECK(Contains(Fixture.Error("SaveScene"), "no file yet"));
	CHECK(Contains(Fixture.Error("NewScene"), "unsaved changes"));
	CHECK(Contains(Fixture.Error("OpenScene", FJson{{"Path", "Level.scene.json"}}), "unsaved changes"));

	const FJson Saved = Fixture.Ok("SaveScene", FJson{{"Path", "Scenes/Level.scene.json"}});
	CHECK(std::filesystem::exists(Fixture.Project / "Scenes" / "Level.scene.json"));
	CHECK(Contains(Saved["File"].get<std::string>(), "Level.scene.json"));
	Fixture.Ok("SaveScene");
	Fixture.Ok("NewScene");
	CHECK(Fixture.Scene().GetRegistry().Num() == 0);
	Fixture.Ok("CreateEntity", FJson{{"Name", "Lost"}});
	Fixture.Ok("OpenScene", FJson{{"Path", Saved["File"]}, {"Discard", true}});
	CHECK_FALSE(Fixture.Scene().FindEntityByName("Keep").IsNull());
	CHECK(Contains(Fixture.Error("OpenScene", FJson{{"Path", "Missing.scene.json"}}), "Cannot open"));
	CHECK(Contains(Fixture.Error("NewScene", FJson{{"Discard", "yes"}}), "true or false"));
}

TEST_CASE("Agents play, step and stop the game, and the scene comes back")
{
	FAgentFixture Fixture;
	Fixture.PlaySystems = [](FScene&, FEngineLoop& Loop) { Loop.AddSystem(std::make_unique<FMoveMeshes>()); };
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateEntity",
			   FJson{{"Name", "Ball"}, {"Components", {{"MeshRenderer", {{"Mesh", "builtin:Sphere"}}}}}});
	CHECK(Contains(Fixture.Error("Step"), "Play first"));
	CHECK(Contains(Fixture.Error("Stop"), "Not playing"));

	Fixture.Ok("CreateEntity", FJson{{"Name", "Gate"}, {"Components", {{"Joint", FJson::object()}}}});
	const auto GetJoint = [&Fixture]
	{ return Fixture.Ok("GetEntity", FJson{{"Entity", "Gate"}})["Components"]["Joint"]; };
	CHECK_FALSE(GetJoint().contains("Position"));
	Fixture.Ok("Play");
	CHECK(Contains(Fixture.Error("Play"), "Already playing"));
	// What only the running game writes is shown while it runs.
	CHECK(GetJoint()["Position"] == 0);
	CHECK(Fixture.Ok("GetScene")["Playing"] == true);
	CHECK(Fixture.Ok("Step", FJson{{"Frames", 30}})["Frame"] == 30);
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", "Ball"}})["Components"]["Transform"]["Position"][0].get<float>() ==
		  doctest::Approx(0.5f).epsilon(0.05));
	CHECK(Contains(Fixture.Error("SaveScene", FJson{{"Path", "Played.scene.json"}}), "Stop playing first"));
	CHECK(Contains(Fixture.Error("NewScene", FJson{{"Discard", true}}), "Stop playing first"));
	CHECK(Contains(Fixture.Error("Undo"), "while playing"));
	CHECK(Contains(Fixture.Error("Step", FJson{{"Frames", 0}}), "\"Frames\" must be a whole number from 1"));

	Fixture.Ok("Stop");
	CHECK(Fixture.Ok("GetEntity", FJson{{"Entity", "Ball"}})["Components"]["Transform"]["Position"][0] == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Agents take screenshots through the editor camera or the scene's camera")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateEntity", FJson{{"Name", "Sun"}, {"Components", {{"DirectionalLight", FJson::object()}}}});
	const FJson BoxComponents{{"Transform", {{"Position", {5, 0, 0}}}},
							  {"MeshRenderer", {{"Mesh", "builtin:Cube"}, {"BaseColor", {1, 0, 0, 1}}}}};
	Fixture.Ok("CreateEntity", FJson{{"Name", "Box"}, {"Components", BoxComponents}});

	const FJson Shot =
		Fixture.Ok("Screenshot", FJson{{"Path", "Shots/Box.png"}, {"Width", 64}, {"Height", 48}, {"Focus", "Box"}});
	const std::optional<FImageData> Image = LoadImageFromFile((Fixture.Project / "Shots" / "Box.png").string());
	REQUIRE(Image.has_value());
	CHECK(Image->Width == 64);
	CHECK(Image->Height == 48);
	// Framed on the box, its red fills the middle.
	const FColor8 Middle = Image->GetPixel(32, 24);
	CHECK(Middle.R > 100);
	CHECK(Middle.G < 60);

	CHECK(Fixture.Error("Screenshot", FJson{{"Path", "NoCamera.png"}, {"Camera", "Scene"}}) ==
		  "The scene has no camera");
	CHECK(Contains(Fixture.Error("Screenshot", FJson{{"Path", "X.png"}, {"Camera", "Top"}}), "\"Camera\" must be"));
	CHECK(Contains(Fixture.Error("Screenshot", FJson{{"Path", "X.png"}, {"Width", 0}}), "\"Width\""));
	Fixture.Ok("CreateEntity", FJson{{"Name", "Camera"}, {"Components", {{"Camera", FJson::object()}}}});
	Fixture.Ok("Screenshot", FJson{{"Path", "Game.png"}, {"Camera", "Scene"}, {"Width", 32}, {"Height", 32}});
	CHECK(std::filesystem::exists(Fixture.Project / "Game.png"));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Agents see particle systems as they are after some time")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	// White, and as large as the image from its beginning on; it begins after a second.
	Fixture.Ok("CreateEntity",
			   FJson{{"Name", "Fog"},
					 {"Components",
					  {{"ParticleSystem",
						{{"SpawnRate", 1.0f},
						 {"Lifetime", {100, 100}},
						 {"Speed", {0, 0}},
						 {"Size", {1.5f, 1.5f}},
						 {"FadeIn", 0},
						 {"EndColor", {1, 1, 1, 1}},
						 {"Intensity", 5.0f}}}}}});
	const uint64 NumUndoSteps = Fixture.Ok("GetScene")["Entities"].size();
	const auto GetMiddle = [&Fixture](const char* Name, FJson Arguments)
	{
		Arguments.update(FJson{{"Path", Name}, {"Width", 32}, {"Height", 32}, {"Focus", "Fog"}});
		Fixture.Ok("Screenshot", Arguments);
		const std::optional<FImageData> Image = LoadImageFromFile((Fixture.Project / Name).string());
		REQUIRE(Image.has_value());
		return Image->GetPixel(16, 16);
	};
	const FColor8 Before = GetMiddle("Before.png", FJson{{"ParticleSeconds", 0.5}});
	const FColor8 After = GetMiddle("After.png", FJson::object());
	CHECK(After.R > Before.R + 60);
	// Each image shows the time it asks for, whatever the one before.
	CHECK(GetMiddle("Again.png", FJson{{"ParticleSeconds", 0.5}}) == Before);
	CHECK(GetMiddle("AtOnce.png", FJson{{"ParticleSeconds", 0}}) == Before);
	CHECK(Contains(Fixture.Error("Screenshot", FJson{{"Path", "X.png"}, {"ParticleSeconds", -1}}),
				   "\"ParticleSeconds\""));
	CHECK(Fixture.Ok("GetScene")["Entities"].size() == NumUndoSteps);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Agents find paths over the nav mesh and see it in screenshots")
{
	FAgentFixture Fixture;
	Fixture.bFakeNavigation = true;
	REQUIRE_AGENT_FIXTURE(Fixture);
	const FJson Points{{"From", {-1, 0, 0}}, {"To", {1, 0, 0}}};
	CHECK(Contains(Fixture.Error("FindPath", Points), "The scene has no nav mesh"));
	const FJson Empty = Fixture.Run("Screenshot", FJson{{"Path", "Empty.png"}, {"ShowNavMesh", true}});
	CHECK(Empty["Ok"] == true);
	CHECK(Empty["Warnings"][0] == "The scene has no nav mesh to show");

	Fixture.Ok("CreateEntity", FJson{{"Name", "Bounds"}, {"Components", {{"NavMeshBounds", {{"Size", {8, 4, 8}}}}}}});
	Fixture.Ok("CreateEntity", FJson{{"Name", "Guard"}, {"Components", {{"Transform", {{"Position", {3, 1, 4}}}}}}});
	FJson Path = Fixture.Ok("FindPath", Points);
	CHECK(Path["Points"] == FJson::array({{-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}));
	CHECK(Path["Length"] == 2.0f);
	CHECK(Path["Partial"] == false);
	// From where an entity is, and as far as the nav mesh goes.
	Path = Fixture.Ok("FindPath", FJson{{"From", "Guard"}, {"To", {30, 0, 4}}});
	CHECK(Path["Points"][0] == FJson::array({3.0f, 1.0f, 4.0f}));
	CHECK(Path["Points"][1] == FJson::array({4.0f, 0.0f, 4.0f}));
	CHECK(Path["Partial"] == true);

	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", {0, 50, 0}}, {"To", {1, 0, 0}}}),
				   "\"From\" is not near the nav mesh"));
	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", {0, 0, 0}}, {"To", {1, 50, 0}}}),
				   "\"To\" is not near the nav mesh"));
	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", {0, 0, 0}}}), "\"To\" is required"));
	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", {0, 0}}, {"To", {1, 0, 0}}}), "must be a place [x, y, z]"));
	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", {0, "1", 0}}, {"To", {1, 0, 0}}}), "must be a place"));
	CHECK(Contains(Fixture.Error("FindPath", FJson{{"From", "Nobody"}, {"To", {1, 0, 0}}}), "\"From\": "));

	const auto GetMiddle = [&Fixture](const char* Name, bool bShowNavMesh)
	{
		Fixture.Ok(
			"Screenshot",
			FJson{{"Path", Name}, {"Width", 32}, {"Height", 32}, {"Focus", "Bounds"}, {"ShowNavMesh", bShowNavMesh}});
		const std::optional<FImageData> Image = LoadImageFromFile((Fixture.Project / Name).string());
		REQUIRE(Image.has_value());
		return Image->GetPixel(16, 16);
	};
	const FColor8 Without = GetMiddle("Without.png", false);
	const FColor8 With = GetMiddle("With.png", true);
	CHECK(With.G > Without.G + 40);
	CHECK(With.R < Without.R + 20);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Agents hear that an editor has no navigation")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	CHECK(Fixture.Error("FindPath", FJson{{"From", {0, 0, 0}}, {"To", {1, 0, 0}}}) ==
		  "This editor was built without navigation");
	CHECK(Fixture.Error("Screenshot", FJson{{"Path", "X.png"}, {"ShowNavMesh", true}}) ==
		  "This editor was built without navigation");
}

TEST_CASE("Agents list and describe classes, reload and compile the code")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	// Without code of its own a project has the engine's classes.
	FJson Classes = Fixture.Ok("ListClasses");
	CHECK(Classes["Scripts"] == FJson::array());
	const auto Actor = std::find_if(Classes["Classes"].begin(),
									Classes["Classes"].end(),
									[](const FJson& Class) { return Class["Name"] == "Actor"; });
	REQUIRE(Actor != Classes["Classes"].end());
	CHECK((*Actor)["Parent"] == "Object");
	CHECK((*Actor)["Header"] == "Gameplay/Actor.h");
	CHECK_FALSE(Actor->contains("NotPlaceable"));
	const auto Find = [&Classes](std::string_view Name)
	{
		for (const FJson& Class : Classes["Classes"])
		{
			if (Class["Name"].is_string() && Class["Name"].get<std::string>() == Name)
			{
				return Class;
			}
		}
		return FJson::object();
	};
	CHECK(Find("GameModeBase")["NotPlaceable"] == true);
	CHECK(Find("PlayerController")["NotPlaceable"] == true);
	CHECK(Find("ActorComponent")["Abstract"] == true);
	CHECK_FALSE(Find("ActorComponent").contains("NotPlaceable"));
	CHECK(Fixture.Ok("DescribeClass", FJson{{"Class", "Actor"}})["Component"] == "Actor");
	CHECK(Contains(Fixture.Error("ReloadCode"), "no code"));
	CHECK(Contains(Fixture.Error("Compile"), "no code to compile"));

	FFakeEditorScripting Scripting;
	Fixture.Editor->SetScripting(&Scripting);
	CHECK(Fixture.Ok("ListClasses")["Scripts"] == FJson{"Game.Enemy", "Game.Player"});
	const FJson Player = Fixture.Ok("DescribeClass", FJson{{"Class", "Game.Player"}});
	CHECK(Player["Component"] == "Script");
	CHECK(Player["Fields"]["Speed"] == FJson{{"Type", "Float"}, {"Value", 2}});
	CHECK(Player["Fields"]["Title"] == FJson{{"Type", "String"}, {"Value", "Hero"}});
	CHECK(Contains(Fixture.Error("DescribeClass", FJson{{"Class", "Game.Nobody"}}), "ListClasses"));
	Fixture.Ok("ReloadCode");
	CHECK(Scripting.NumReloads == 1);

	Fixture.Editor->SetScriptBuild(MakeTestChild(0, {"Game -> Game.dll"}));
	const FJson Built = Fixture.Ok("Compile");
	CHECK(Built["Succeeded"] == true);
	CHECK(Built["Output"][0]["Message"] == "Game -> Game.dll");
	CHECK(Scripting.NumReloads == 2);

	Fixture.Editor->SetScriptBuild(MakeTestChild(1, {"Game.cs(1,1): error CS1002: ; expected"}));
	const FJson Failed = Fixture.Run("Compile");
	CHECK(Failed["Ok"] == false);
	CHECK(Failed["Result"]["Succeeded"] == false);
	CHECK(Failed["Result"]["Output"][0]["Verbosity"] == "Error");
	CHECK(Scripting.NumReloads == 2);
	Fixture.Editor->SetScripting(nullptr);
}

TEST_CASE("When the game quits during a Step, play stops and the agent is told")
{
	FAgentFixture Fixture;
	Fixture.PlaySystems = [](FScene&, FEngineLoop& Loop)
	{
		struct FQuitInThirdUpdate final : FSystem
		{
			explicit FQuitInThirdUpdate(FEngineLoop& InLoop) : Loop(InLoop) {}
			void OnUpdate(FScene&, double) override
			{
				if (++Updates == 3)
				{
					Loop.RequestQuit();
				}
			}
			FEngineLoop& Loop;
			int32 Updates = 0;
		};
		Loop.AddSystem(std::make_unique<FQuitInThirdUpdate>(Loop));
	};
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("Play");
	const FJson Stepped = Fixture.Ok("Step", FJson{{"Frames", 2}});
	CHECK(Stepped["Frame"] == 2);
	CHECK_FALSE(Stepped.contains("Quit"));

	const FJson Response = Fixture.Run("Step", FJson{{"Frames", 10}});
	CHECK(Response["Ok"] == true);
	CHECK(Response["Result"]["Quit"] == true);
	REQUIRE(Response.contains("Warnings"));
	CHECK(Contains(Response["Warnings"][0].get<std::string>(), "play stopped"));
	CHECK_FALSE(Fixture.Editor->IsPlaying());
	CHECK(Contains(Fixture.Error("Step"), "Not playing"));
}

TEST_CASE("The agent is told when the game plays another scene, and sees its entities")
{
	FAgentFixture Fixture;
	Fixture.PlaySystems = [](FScene&, FEngineLoop& Loop)
	{
		struct FOpenCrate final : FSystem
		{
			explicit FOpenCrate(FEngineLoop& InLoop) : Loop(InLoop) {}
			void OnUpdate(FScene&, double) override
			{
				if (Loop.GetScenePath().empty())
				{
					Loop.RequestScene("Prefabs/Crate.prefab.json");
				}
			}
			FEngineLoop& Loop;
		};
		Loop.AddSystem(std::make_unique<FOpenCrate>(Loop));
	};
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateEntity", FJson{{"Name", "Hero"}});
	CHECK_FALSE(Fixture.Ok("GetScene").contains("PlayingScene"));
	Fixture.Ok("Play");
	CHECK_FALSE(Fixture.Ok("Step").contains("PlayingScene"));
	CHECK(Fixture.Ok("Step")["PlayingScene"] == "Prefabs/Crate.prefab.json");
	const FJson Scene = Fixture.Ok("GetScene");
	CHECK(Scene["PlayingScene"] == "Prefabs/Crate.prefab.json");
	CHECK(Scene["Entities"][0]["Name"] == "Crate");
	Fixture.Ok("GetEntity", FJson{{"Entity", Scene["Entities"][0]["Entity"]}});
	Fixture.Ok("Stop");
	CHECK_FALSE(Fixture.Ok("GetScene").contains("PlayingScene"));
	CHECK(Fixture.Ok("GetScene")["Entities"][0]["Name"] == "Hero");
}

TEST_CASE("The agent API says when the game has paused itself, which the editor's own pause is not")
{
	FAgentFixture Fixture;
	Fixture.PlaySystems = [](FScene&, FEngineLoop& Loop)
	{
		struct FPauseInThirdUpdate final : FSystem
		{
			explicit FPauseInThirdUpdate(FEngineLoop& InLoop) : Loop(InLoop) {}
			void OnUpdate(FScene&, double) override { Loop.SetPaused(++Updates == 3); }
			void OnPausedUpdate(FScene&, double) override { Loop.SetPaused(false); }
			FEngineLoop& Loop;
			int32 Updates = 0;
		};
		Loop.AddSystem(std::make_unique<FPauseInThirdUpdate>(Loop));
	};
	REQUIRE_AGENT_FIXTURE(Fixture);
	CHECK_FALSE(Fixture.Editor->IsGamePaused());
	Fixture.Ok("Play");
	CHECK_FALSE(Fixture.Ok("Step", FJson{{"Frames", 2}}).contains("GamePaused"));
	CHECK(Fixture.Ok("Step")["GamePaused"] == true);
	CHECK(Fixture.Editor->IsGamePaused());
	CHECK_FALSE(Fixture.Editor->IsPaused());
	const FJson Stepped = Fixture.Ok("Step");
	CHECK(Stepped["Frame"] == 4);
	CHECK_FALSE(Stepped.contains("GamePaused"));
}

TEST_CASE("Agents export the game once the project is ready, and hear when the scene is not saved")
{
	{
		FAgentFixture Fixture;
		REQUIRE_AGENT_FIXTURE(Fixture);
		CHECK(Contains(Fixture.Error("ExportGame", FJson{{"Path", "Export"}}), "no Player app"));
	}
	FAgentFixture Fixture;
	Fixture.bFakePlayer = true;
	REQUIRE_AGENT_FIXTURE(Fixture);
	CHECK(Fixture.Error("ExportGame") == "\"Path\" is required");
	CHECK(Contains(Fixture.Error("ExportGame", FJson{{"Path", "Export"}}), "Cannot read"));
	CHECK_FALSE(std::filesystem::exists(Fixture.Project / "Export"));

	std::ofstream(Fixture.Project / "Project.json") << R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Name": "AgentGame", "StartScene": "Scenes/Main.scene.json" })";
	Fixture.Ok("CreateEntity", FJson{{"Name", "Saved"}});
	Fixture.Ok("SaveScene", FJson{{"Path", "Scenes/Main.scene.json"}});
	const FJson Exported = Fixture.Ok("ExportGame", FJson{{"Path", "Export"}});
	CHECK(Exported["Executable"] == PathToUtf8(Fixture.Project / "Export" / "AgentGame.exe"));
	CHECK(Exported["Files"] ==
		  FJson{"AgentGame.exe", "Prefabs/Crate.prefab.json", "Project.json", "Scenes/Main.scene.json"});
	CHECK(std::filesystem::exists(Fixture.Project / "Export" / "Scenes" / "Main.scene.json"));

	// A debug build says that its games are not for others; a release build has nothing to say.
	const FJson Clean = Fixture.Run("ExportGame", FJson{{"Path", "Export"}});
	CHECK(Clean.contains("Warnings") == bIsDebugBuild);
	if (Clean.contains("Warnings"))
	{
		REQUIRE(Clean["Warnings"].size() == 1);
		CHECK(Contains(Clean["Warnings"][0].get<std::string>(), "debug build"));
	}

	// An icon that cannot be used is worth a warning, as is, on Windows, a player that cannot have one.
	std::ofstream(Fixture.Project / "Icon.png") << "no image";
	const FJson NoImage = Fixture.Run("ExportGame", FJson{{"Path", "Export"}});
	CHECK(NoImage["Ok"] == true);
	CHECK(Contains(NoImage["Warnings"][0].get<std::string>(), "The icon Icon.png is no image"));
	REQUIRE(SavePng((Fixture.Project / "Icon.png").string(), FImageData::CreateSolid(16, 16, FColor8{})));
#if defined(_WIN32)
	const FJson NoProgram = Fixture.Run("ExportGame", FJson{{"Path", "Export"}});
	CHECK(NoProgram["Ok"] == true);
	CHECK(Contains(NoProgram["Warnings"][0].get<std::string>(), "Cannot put the icon into"));
#else
	Fixture.Ok("ExportGame", FJson{{"Path", "Export"}});
#endif
	std::filesystem::remove(Fixture.Project / "Icon.png");

	// The game gets the files on disk, so an agent hears about changes it has not saved.
	Fixture.Ok("CreateEntity", FJson{{"Name", "Unsaved"}});
	const FJson Response = Fixture.Run("ExportGame", FJson{{"Path", "Export"}});
	CHECK(Response["Ok"] == true);
	REQUIRE(Response.contains("Warnings"));
	CHECK(Contains(Response["Warnings"][0].get<std::string>(), "unsaved changes"));
	CHECK(Contains(Fixture.Error("ExportGame", FJson{{"Path", "."}}), "project folder"));
}

TEST_CASE("Agents read the log from where they left off, and lists of requests stop at the first failure")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	const FJson First = Fixture.Ok("GetLog");
	const size_t Next = First["Next"].get<size_t>();
	PP_LOG(Editor, Warning, "Something to read");
	PP_LOG(Build, Log, "Compiling");
	const FJson New = Fixture.Ok("GetLog", FJson{{"Since", Next}});
	REQUIRE(New["Lines"].size() == 2);
	CHECK(New["Lines"][0] == FJson{{"Verbosity", "Warning"}, {"Category", "Editor"}, {"Message", "Something to read"}});
	CHECK(New["Next"] == Next + 2);
	CHECK(Fixture.Ok("GetLog", FJson{{"Since", Next}, {"MaxVerbosity", "Warning"}})["Lines"].size() == 1);
	CHECK(Fixture.Ok("GetLog", FJson{{"Since", Next}, {"Category", "Build"}})["Lines"][0]["Message"] == "Compiling");
	CHECK(Contains(Fixture.Error("GetLog", FJson{{"MaxVerbosity", "Loud"}}), "MaxVerbosity"));

	const FJson Responses =
		Fixture.Api->ExecuteAll(FJson{FJson{{"Command", "CreateEntity"}, {"Args", {{"Name", "A"}}}},
									  FJson{{"Command", "GetEntity"}, {"Args", {{"Entity", "B"}}}},
									  FJson{{"Command", "CreateEntity"}, {"Args", {{"Name", "C"}}}}});
	REQUIRE(Responses.size() == 3);
	CHECK(Responses[0]["Ok"] == true);
	CHECK(Responses[1]["Ok"] == false);
	CHECK(Responses[2] ==
		  FJson{{"Ok", false}, {"Error", "Skipped after an earlier request failed"}, {"Command", "CreateEntity"}});
	CHECK(Fixture.Scene().FindEntityByName("C").IsNull());
	CHECK(Fixture.Api->ExecuteAll(FJson::object())[0]["Ok"] == false);
}

TEST_CASE("Served over a stream, each line is a request and gets a line back")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	std::istringstream In("{\"Command\": \"CreateEntity\", \"Args\": {\"Name\": \"A\"}, \"Id\": 1}\r\n"
						  "\n"
						  "   \n"
						  "not json\n"
						  "[{\"Command\": \"GetEntity\", \"Args\": {\"Entity\": \"A\"}}, {\"Command\": \"Fly\"}]\n"
						  "{\"Command\": \"GetScene\"}");
	std::ostringstream Out;
	Fixture.Api->Serve(In, Out);

	std::istringstream Lines(Out.str());
	std::vector<FJson> Responses;
	for (std::string Line; std::getline(Lines, Line);)
	{
		std::optional<FJson> Response = ParseJson(Line);
		REQUIRE(Response.has_value());
		Responses.push_back(std::move(*Response));
	}
	REQUIRE(Responses.size() == 4);
	CHECK(Responses[0]["Ok"] == true);
	CHECK(Responses[0]["Id"] == 1);
	CHECK(Responses[1]["Ok"] == false);
	CHECK(Contains(Responses[1]["Error"].get<std::string>(), "The line is not JSON"));
	REQUIRE(Responses[2].is_array());
	CHECK(Responses[2][0]["Result"]["Name"] == "A");
	CHECK(Responses[2][1]["Ok"] == false);
	CHECK(Responses[3]["Result"]["Entities"].size() == 1);
}

namespace
{
/** Records, each frame, what the game reads of the Left key. */
class FRecordInput final : public FSystem
{
public:
	FRecordInput(const FInputState& InInput, std::vector<std::string>& InFrames) : Input(InInput), Frames(InFrames) {}

	void OnUpdate(FScene&, double) override
	{
		std::string Frame = Input.IsKeyDown(EKey::Left) ? "down" : "up";
		Frame += Input.WasKeyPressed(EKey::Left) ? " pressed" : "";
		Frame += Input.WasKeyReleased(EKey::Left) ? " released" : "";
		Frame += Input.IsMouseButtonDown(EMouseButton::Right) ? " right" : "";
		Frames.push_back(Frame);
	}

private:
	const FInputState& Input;
	std::vector<std::string>& Frames;
};
} // namespace

TEST_CASE("Agents hold keys for the game, which sees each press and release in one frame")
{
	FAgentFixture Fixture;
	std::vector<std::string> Frames;
	Fixture.PlaySystems = [&Fixture, &Frames](FScene&, FEngineLoop& Loop)
	{ Loop.AddSystem(std::make_unique<FRecordInput>(Fixture.Editor->GetGameInput(), Frames)); };
	REQUIRE_AGENT_FIXTURE(Fixture);

	CHECK(Fixture.Ok("SetInput", FJson{{"Keys", {"Left", "Space"}}, {"MouseButtons", {"Right"}}})["Keys"] ==
		  FJson{"Space", "Left"});
	Fixture.Ok("Play");
	Fixture.Ok("Step", FJson{{"Frames", 2}});
	Fixture.Ok("SetInput", FJson{{"Keys", FJson::array()}, {"MousePosition", {10, 20}}});
	Fixture.Ok("Step", FJson{{"Frames", 2}});
	CHECK(Frames == std::vector<std::string>{"down pressed right", "down right", "up released", "up"});
	CHECK(Fixture.Editor->GetGameInput().GetCursorPosition() == glm::dvec2(10.0, 20.0));

	CHECK(Contains(Fixture.Error("SetInput", FJson{{"Keys", {"Jump"}}}), "\"Jump\" is not one of the names"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"Keys", "Left"}}), "must be an array"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"MousePosition", {1}}}), "[x, y]"));
	Fixture.Ok("Stop");
}

TEST_CASE("Agents hold a gamepad for the game")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FInputState& Input = Fixture.Editor->GetGameInput();
	Fixture.Ok("SetInput");
	CHECK_FALSE(Input.IsGamepadConnected());
	const FJson Held = {{"GamepadButtons", {"FaceBottom", "LeftTrigger"}},
						{"GamepadAxes", {{"LeftX", -0.5}, {"RightTrigger", 0.25}, {"RightY", 7}}}};
	Fixture.Ok("SetInput", Held);
	CHECK(Input.IsGamepadConnected());
	CHECK(Input.IsUsingGamepad());
	CHECK(Input.WasGamepadButtonPressed(EGamepadButton::FaceBottom));
	CHECK(Input.WasGamepadButtonPressed(EGamepadButton::LeftTrigger));
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::RightTrigger));
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftX) == -0.5f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightTrigger) == 0.25f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightY) == 1.0f);

	// What stays held is not pressed again, and what is left out is let go of.
	Input.BeginFrame();
	Fixture.Ok("SetInput", Held);
	CHECK_FALSE(Input.WasGamepadButtonPressed(EGamepadButton::FaceBottom));
	CHECK_FALSE(Input.WasGamepadButtonPressed(EGamepadButton::LeftTrigger));
	CHECK_FALSE(Input.WasGamepadButtonReleased(EGamepadButton::LeftTrigger));
	Fixture.Ok("SetInput", FJson{{"Keys", {"W"}}});
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::FaceBottom));
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::LeftTrigger));
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftX) == 0.0f);
	CHECK_FALSE(Input.IsUsingGamepad());

	CHECK(Contains(Fixture.Error("SetInput", FJson{{"GamepadButtons", {"A"}}}), "\"A\" is not one of the names"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"GamepadAxes", {1, 0}}}), "must be an object"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"GamepadAxes", {{"Left", 1}}}}), "\"Left\" must be one of"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"GamepadAxes", {{"LeftX", "far"}}}}), "its value a number"));
}

TEST_CASE("Agents put the cursor over a widget, on a screen of any shape")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	// 200 x 100 in the bottom right corner.
	const FJson Corner = {1, 1};
	Fixture.Ok(
		"CreateEntity",
		FJson{{"Name", "Play"},
			  {"Components",
			   {{"Widget",
				 {{"AnchorMin", Corner}, {"AnchorMax", Corner}, {"Alignment", Corner}, {"Size", {200, 100}}}}}}});
	Fixture.Ok("CreateEntity", FJson{{"Name", "Rock"}});
	const FInputState& Input = Fixture.Editor->GetGameInput();

	// The screen of a screenshot, unless another is named.
	const FJson First = Fixture.Ok("SetInput", FJson{{"MouseOver", "Play"}, {"MouseButtons", {"Left"}}});
	const double Scale = 450.0 / 1080.0;
	CHECK(First["MousePosition"][0].get<double>() == doctest::Approx(800.0 - 100.0 * Scale));
	CHECK(First["MousePosition"][1].get<double>() == doctest::Approx(450.0 - 50.0 * Scale));
	CHECK(Input.GetScreenSize() == glm::dvec2(800.0, 450.0));
	CHECK(Input.IsMouseButtonDown(EMouseButton::Left));
	Fixture.Ok("SetInput", FJson{{"MouseOver", "Play"}, {"ScreenSize", {1080, 2160}}});
	CHECK(Input.GetCursorPosition() == glm::dvec2(980.0, 2110.0));
	Fixture.Ok("SetInput");
	CHECK(Input.GetCursorPosition() == glm::dvec2(980.0, 2110.0));
	CHECK(Input.GetScreenSize() == glm::dvec2(1080.0, 2160.0));

	// One in the world is where the game's camera sees it, which there has to be.
	Fixture.Ok(
		"CreateEntity",
		FJson{{"Name", "Door"},
			  {"Components", {{"Widget", {{"Space", "World"}, {"Alignment", {0.5, 0.5}}, {"Size", {20, 20}}}}}}});
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"MouseOver", "Door"}}), "where the game's camera sees it"));
	Fixture.Ok(
		"CreateEntity",
		FJson{{"Name", "Eye"},
			  {"Components", {{"Camera", FJson::object()}, {"Transform", {{"Position", FJson::array({0, 0, 5})}}}}}});
	Fixture.Ok("SetInput", FJson{{"MouseOver", "Door"}});
	CHECK(Input.GetCursorPosition() == glm::dvec2(540.0, 1080.0));
	Fixture.Ok("DestroyEntity", FJson{{"Entity", "Eye"}});

	CHECK(Contains(Fixture.Error("SetInput", FJson{{"MouseOver", "Rock"}}), "a Widget that is visible"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"MouseOver", "Nobody"}}), "Nobody"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"ScreenSize", {0, 100}}}), "at least [1, 1]"));
	CHECK(Contains(Fixture.Error("SetInput", FJson{{"ScreenSize", 100}}), "two numbers"));

	// A menu needs no camera to be looked at.
	Fixture.Ok("Screenshot", FJson{{"Path", "Menu.png"}, {"Camera", "Scene"}, {"Width", 64}, {"Height", 64}});
	Fixture.Ok("DestroyEntity", FJson{{"Entity", "Play"}});
	CHECK(Contains(Fixture.Error("Screenshot", FJson{{"Path", "Empty.png"}, {"Camera", "Scene"}}), "no camera"));
}

TEST_CASE("While playing, agents read what an entity's running scripts hold")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FFakeEditorScripting Scripting;
	Fixture.Editor->SetScripting(&Scripting);
	Scripting.LiveFrames = 3;
	FJson Scripts = FJson::array();
	Scripts.push_back(FJson{{"Class", "Game.Player"}});
	Scripts.push_back(FJson{{"Class", "Game.Enemy"}});
	FJson Components = FJson::object();
	Components["Script"]["Scripts"] = Scripts;
	Fixture.Ok("CreateEntity", FJson{{"Name", "Hero"}, {"Components", Components}});
	Fixture.Ok("CreateEntity", FJson{{"Name", "Rock"}});

	// Not playing: saved values only.
	CHECK_FALSE(Fixture.Ok("GetEntity", FJson{{"Entity", "Hero"}}).contains("RunningScripts"));

	Fixture.Ok("Play");
	const FJson Hero = Fixture.Ok("GetEntity", FJson{{"Entity", "Hero"}});
	REQUIRE(Hero.contains("RunningScripts"));
	REQUIRE(Hero["RunningScripts"].size() == 1);
	CHECK(Hero["RunningScripts"][0]["Class"] == "Game.Player");
	CHECK(Hero["RunningScripts"][0]["Fields"]["Speed"] == FJson{{"Type", "Float"}, {"Value", 5}});
	CHECK(Hero["RunningScripts"][0]["Fields"]["Title"] == FJson{{"Type", "String"}, {"Value", "Hero"}});
	CHECK_FALSE(Fixture.Ok("GetEntity", FJson{{"Entity", "Rock"}}).contains("RunningScripts"));
	Fixture.Ok("Stop");
	Fixture.Editor->SetScripting(nullptr);
}

TEST_CASE("Agents make ground, change it in strokes, and ask how high it is")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	CHECK(Fixture.Error("DescribeLandscape").find("CreateLandscape") != std::string::npos);
	const FJson Made = Fixture.Ok("CreateLandscape",
								  FJson{{"Name", "Valley"},
										{"Position", FJson::array({10.0, 5.0, 0.0})},
										{"TilesX", 2},
										{"TilesZ", 1},
										{"Spacing", 0.5}});
	CHECK(Made["File"] == "Landscapes/Valley.landscape");
	CHECK(Made["Path"] == "Valley");
	CHECK(Made["Extent"] == FJson::array({64.0f, 32.0f}));
	CHECK(Made["MaxHeight"] == 5.0f);

	FJson Strokes = FJson::array();
	Strokes.push_back(FJson{{"Tool", "Raise"}, {"Way", FJson::array({FJson::array({10, 0})})}, {"Amount", 3}});
	// To the height where the way begins, on the hill.
	Strokes.push_back(FJson{{"Tool", "Flatten"},
							{"Way", FJson::array({FJson::array({10, 0}), FJson::array({30, 0})})},
							{"Radius", 4},
							{"Falloff", 0}});
	Strokes.push_back(FJson{{"Tool", "Paint"}, {"Layer", 2}, {"MinSlope", 20}});
	const FJson Edited = Fixture.Ok("EditLandscape", FJson{{"Entity", "Valley"}, {"Strokes", Strokes}});
	CHECK(Edited["MaxHeight"].get<float>() == doctest::Approx(8.0f));
	FJson Places = FJson::array();
	Places.push_back(FJson::array({25, 0}));
	Places.push_back(FJson::array({25, 4}));
	Places.push_back(FJson::array({25, 12}));
	Places.push_back(FJson::array({1000, 0}));
	const FJson Described = Fixture.Ok("DescribeLandscape", FJson{{"Places", Places}});
	REQUIRE(Described["Places"].size() == 4);
	CHECK(Described["Places"][0]["Height"].get<float>() == doctest::Approx(8.0f));
	CHECK(Described["Places"][0]["Slope"].get<float>() < 1.0f);
	CHECK(Described["Places"][0]["Layers"] == FJson::array({1.0f, 0.0f, 0.0f, 0.0f}));
	CHECK(Described["Places"][1]["Slope"].get<float>() > 20.0f);
	CHECK(Described["Places"][1]["Layers"] == FJson::array({0.0f, 1.0f, 0.0f, 0.0f}));
	CHECK(Described["Places"][2]["Height"].get<float>() == doctest::Approx(5.0f));
	CHECK(Described["Places"][3].is_null());

	// All strokes of a command are one step.
	Fixture.Ok("Undo");
	CHECK(Fixture.Ok("DescribeLandscape")["MaxHeight"] == 5.0f);
	Fixture.Ok("Redo");
	Fixture.Ok("SaveScene", FJson{{"Path", "Valley.scene.json"}});
	Fixture.Ok("NewScene");
	Fixture.Ok("OpenScene", FJson{{"Path", "Valley.scene.json"}});
	CHECK(Fixture.Ok("DescribeLandscape")["MaxHeight"].get<float>() == doctest::Approx(8.0f));
}

TEST_CASE("Agents hear what is wrong with strokes, and nothing changes then")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Ok("CreateLandscape", FJson{{"TilesX", 1}, {"TilesZ", 1}});
	const auto GetError = [&Fixture](FJson Stroke)
	{
		FJson Strokes = FJson::array();
		Strokes.push_back(FJson{{"Tool", "Raise"}});
		Strokes.push_back(std::move(Stroke));
		return Fixture.Error("EditLandscape", FJson{{"Strokes", std::move(Strokes)}});
	};
	CHECK(GetError("Raise").find("Stroke 2: it must be an object") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Dig"}}).find("must be Raise") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Raise"}, {"Way", FJson::array({1, 2})}}).find("[[x, z], ...]") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Paint"}}).find("\"Layer\" is required") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Paint"}, {"Layer", 5}}).find("from 1 to 4") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Flatten"}}).find("needs a \"Height\"") != std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Flatten"}, {"Way", FJson::array({FJson::array({900, 0})})}}).find("beside") !=
		  std::string::npos);
	CHECK(GetError(FJson{{"Tool", "Raise"}, {"Radius", -1}}).find("\"Radius\"") != std::string::npos);
	CHECK(Fixture.Error("EditLandscape", FJson{{"Strokes", 1}}).find("must be a list") != std::string::npos);
	CHECK(Fixture.Ok("DescribeLandscape")["MaxHeight"] == 0.0f);

	FJson Beside = FJson::array();
	Beside.push_back(FJson{{"Tool", "Raise"}, {"Way", FJson::array({FJson::array({900, 0})})}});
	const FJson Response = Fixture.Run("EditLandscape", FJson{{"Strokes", Beside}});
	CHECK(Response["Ok"] == true);
	CHECK(Response["Warnings"] == FJson::array({"Stroke 1 changed nothing"}));

	CHECK(Fixture.Error("CreateLandscape", FJson{{"TilesX", 33}}).find("from 1 to 32") != std::string::npos);
	CHECK(Fixture.Error("CreateLandscape", FJson{{"Heightmap", "None.png"}}).find("cannot be read") !=
		  std::string::npos);
	Fixture.Ok("CreateEntity", FJson{{"Name", "Box"}});
	CHECK(Fixture.Error("DescribeLandscape", FJson{{"Entity", "Box"}}).find("no Landscape") != std::string::npos);
	Fixture.Ok("Play");
	FJson Raise = FJson::array();
	Raise.push_back(FJson{{"Tool", "Raise"}});
	CHECK(Fixture.Error("EditLandscape", FJson{{"Strokes", Raise}}).find("plays") != std::string::npos);
}

TEST_CASE("Agents write materials, and read which nodes there are")
{
	FAgentFixture Fixture;
	Fixture.ShaderCompiler = PP_SHADER_COMPILER;
	REQUIRE_AGENT_FIXTURE(Fixture);
	const FJson All = Fixture.Ok("ListMaterialNodes");
	CHECK(All["Nodes"].size() > 30);
	CHECK(All["Material"][0]["Name"] == "BaseColor");
	const FJson Textures = Fixture.Ok("ListMaterialNodes", FJson{{"Category", "Textures"}})["Nodes"];
	CHECK(Textures.size() < All["Nodes"].size());
	const auto Sample = std::find_if(
		Textures.begin(), Textures.end(), [](const FJson& Node) { return Node["Type"] == "TextureSample"; });
	REQUIRE(Sample != Textures.end());
	CHECK((*Sample)["Inputs"][0]["Name"] == "UV");
	CHECK((*Sample)["Properties"].size() > 1);
	CHECK(Contains(Fixture.Error("ListMaterialNodes", FJson{{"Category", "Cakes"}}), "Cakes"));

	FJson Graph = *ParseJson(R"({ "Shading": "Unlit", "Material": { "Inputs": { "EmissiveColor": "1.RGB" } },
		"Nodes": [ { "Id": 1, "Type": "VectorParameter", "Name": "Glow", "Value": [0, 1, 0, 1] } ] })");
	const FJson Saved = Fixture.Ok("SaveMaterial", FJson{{"Path", "Materials/Glow.material"}, {"Material", Graph}});
	CHECK(Saved["Material"] == "Materials/Glow.material");
	CHECK(Saved["Parameters"]["Glow"] == FJson::array({0.0f, 1.0f, 0.0f, 1.0f}));
	const FJson Child =
		*ParseJson(R"({ "Parent": "Materials/Glow.material", "Parameters": { "Glow": [0, 0, 1, 1] } })");
	CHECK(Fixture.Ok("SaveMaterial",
					 FJson{{"Path", "Materials/Blue.material"}, {"Material", Child}})["Parameters"]["Glow"][2] == 1.0f);
	const FJson Read = Fixture.Ok("GetMaterial", FJson{{"Path", "Materials/Glow.material"}});
	CHECK(Read["Material"]["Shading"] == "Unlit");
	CHECK(Read["Parameters"] == Saved["Parameters"]);

	// A mesh has it at once, and has what it becomes at once as well: no time passes between commands.
	const FJson Box = Fixture.Ok("CreateEntity", *ParseJson(R"({ "Name": "Box", "Components": { "MeshRenderer": {
									"Mesh": "builtin:Cube", "Material": "Materials/Glow.material" } } })"));
	const auto ReadMiddle = [&Fixture]
	{
		Fixture.Ok("Screenshot", *ParseJson(R"({ "Path": "Shot.png", "Width": 64, "Height": 64, "Focus": "Box" })"));
		const std::optional<FImageData> Image = LoadImageFromFile((Fixture.Project / "Shot.png").string());
		REQUIRE(Image);
		return GetPixel(Image->Pixels, 64, 32, 32);
	};
	CHECK(ReadMiddle().G > 150);
	CHECK(ReadMiddle().R < 60);
	Graph["Nodes"][0]["Value"] = FJson::array({1, 0, 0, 1});
	Fixture.Ok("SaveMaterial", FJson{{"Path", "Materials/Glow.material"}, {"Material", Graph}});
	CHECK(ReadMiddle().R > 150);
	CHECK(ReadMiddle().G < 60);

	// What cannot be used is refused, and the file stays as it was.
	Graph["Material"]["Inputs"]["EmissiveColor"] = "7";
	const FJson Warned = Fixture.Run("SaveMaterial", FJson{{"Path", "Materials/Other.material"}, {"Material", Graph}});
	CHECK(Warned["Ok"] == true);
	CHECK(Warned["Warnings"].size() == 1);
	const FJson Bad = *ParseJson(R"({ "Material": { "Inputs": { "BaseColor": "2" } }, "Nodes": [
		{ "Id": 1, "Type": "VectorParameter", "Name": "A" },
		{ "Id": 2, "Type": "AppendVector", "Inputs": { "A": "1.RGBA", "B": "1.RGBA" } } ] })");
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "Materials/Glow.material"}, {"Material", Bad}}),
				   "cannot be compiled"));
	CHECK(Fixture.Ok("GetMaterial", FJson{{"Path", "Materials/Glow.material"}})["Material"]["Shading"] == "Unlit");
	const FJson Circle = *ParseJson(R"({ "Parent": "Materials/Blue.material" })");
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "Materials/Glow.material"}, {"Material", Circle}}),
				   "child of it"));
	const FJson Orphan = *ParseJson(R"({ "Parent": "Materials/Gone.material" })");
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "Materials/New.material"}, {"Material", Orphan}}),
				   "Gone.material"));
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "../A.material"}, {"Material", Child}}), "inside"));
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "A.json"}, {"Material", Child}}), ".material"));
	CHECK(Contains(Fixture.Error("SaveMaterial", FJson{{"Path", "A.material"}, {"Material", 3}}), "object"));
	CHECK(Contains(Fixture.Error("GetMaterial", FJson{{"Path", "Gone.material"}}), "Cannot read"));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Agents make classes of nodes, and read which nodes there are and what classes have for them")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	Fixture.Editor->SetGameModule("");

	const FJson All = Fixture.Ok("ListBlueprintNodes")["Nodes"];
	CHECK(All.size() > 100);
	const FJson Flow = Fixture.Ok("ListBlueprintNodes", FJson{{"Category", "Flow"}})["Nodes"];
	CHECK(Flow.size() < All.size());
	const auto Find = [](const FJson& Entries, const char* Key, std::string_view Name)
	{
		for (const FJson& Entry : Entries)
		{
			if (Entry[Key].get<std::string>() == Name)
			{
				return Entry;
			}
		}
		return FJson::object();
	};
	const FJson Delay = Find(Flow, "Type", "Delay");
	CHECK(Delay["Use"] == "Flow");
	CHECK(Find(Delay["Inputs"], "Name", "Seconds")["Type"] == "Float");
	CHECK(Find(All, "Type", "InputAction")["Settings"][0]["Name"] == "Action");
	CHECK(Find(All, "Type", "Call")["MorePins"].is_string());
	CHECK(Contains(Fixture.Error("ListBlueprintNodes", FJson{{"Category", "Cakes"}}), "Cakes"));

	const FJson Actor = Fixture.Ok("DescribeClass", FJson{{"Class", "Actor"}});
	const FJson Offset = Find(Actor["Functions"], "Name", "AddActorWorldOffset");
	CHECK(Offset["Parameters"][0]["Type"] == "Vector");
	CHECK(Find(Actor["Functions"], "Name", "GetActorLocation")["Pure"] == true);
	CHECK(Find(Actor["Functions"], "Name", "GetActorLocation")["Result"] == "Vector");
	// Abstract classes have something for nodes too.
	const FJson Component = Fixture.Ok("DescribeClass", FJson{{"Class", "ActorComponent"}});
	CHECK(Component["Abstract"] == true);
	CHECK(Component["Component"] == "Actor");

	FJson Lift = *ParseJson(R"({ "Parent": "Actor", "Description": "Goes up",
		"Variables": [ { "Name": "Speed", "Type": "Float", "Default": 2, "Editable": true } ],
		"Nodes": [ { "Id": 1, "Type": "Tick", "Then": "2" },
			{ "Id": 2, "Type": "Call", "Class": "Actor", "Function": "AddActorWorldOffset", "Inputs": { "Offset": "3" } },
			{ "Id": 3, "Type": "MakeVector", "Inputs": { "Y": "4" } },
			{ "Id": 4, "Type": "GetVariable", "Variable": "Speed" } ] })");
	const auto Save = [&Fixture](const char* Path, const FJson& Blueprint)
	{ return Fixture.Run("SaveBlueprint", FJson{{"Path", Path}, {"Blueprint", Blueprint}}); };
	const FJson Saved = Save("Blueprints/Lift.blueprint", Lift);
	INFO(WriteJson(Saved));
	REQUIRE(Saved["Ok"] == true);
	CHECK_FALSE(Saved.contains("Warnings"));
	CHECK(Saved["Result"]["Class"] == "Lift");

	// It is a class like any other, at once.
	const FJson Entry = Find(Fixture.Ok("ListClasses")["Classes"], "Name", "Lift");
	CHECK(Entry["Parent"] == "Actor");
	CHECK(Entry["Blueprint"] == "Blueprints/Lift.blueprint");
	CHECK_FALSE(Entry.contains("Header"));
	const FJson Described = Fixture.Ok("DescribeClass", FJson{{"Class", "Lift"}});
	CHECK(Described["Fields"]["Speed"]["Value"] == 2.0f);
	CHECK(Find(Described["Variables"], "Name", "Speed")["Type"] == "Float");
	const FJson Made = Fixture.Run(
		"CreateEntity",
		*ParseJson(R"({ "Name": "Lift", "Components": { "Actor": { "Classes": [ { "Class": "Lift" } ] } } })"));
	CHECK(Made["Ok"] == true);
	CHECK_FALSE(Made.contains("Warnings"));
	Fixture.Ok("ReloadCode");
	CHECK(Fixture.Editor->HasCode());

	// Places came by themselves, and the document can be given back as it is.
	const FJson Read = Fixture.Ok("GetBlueprint", FJson{{"Path", "Blueprints/Lift.blueprint"}});
	CHECK(Read["Class"] == "Lift");
	CHECK(Read["Problems"].empty());
	CHECK(Read["Blueprint"]["Nodes"][0]["Position"] != Read["Blueprint"]["Nodes"][1]["Position"]);
	CHECK(Save("Blueprints/Lift.blueprint", Read["Blueprint"])["Ok"] == true);

	// A node with a mistake in it is saved, and told of.
	Lift["Nodes"][3]["Variable"] = "Sped";
	const FJson Warned = Save("Blueprints/Lift.blueprint", Lift);
	CHECK(Warned["Ok"] == true);
	REQUIRE(Warned["Warnings"].size() == 1);
	CHECK(Contains(Warned["Warnings"][0].get<std::string>(), "Node 4 (Get Sped)"));
	CHECK(Fixture.Ok("GetBlueprint", FJson{{"Path", "Blueprints/Lift.blueprint"}})["Problems"].size() == 1);

	// What can be no class is refused, and nothing is written.
	const auto Refuse = [&Save](const char* Path, const FJson& Blueprint)
	{
		const FJson Response = Save(Path, Blueprint);
		INFO(WriteJson(Response));
		REQUIRE(Response["Ok"] == false);
		return Response["Error"].get<std::string>();
	};
	CHECK(Contains(Refuse("Other/Lift.blueprint", Lift), "Blueprints/Lift.blueprint"));
	CHECK(Contains(Refuse("Pawn.blueprint", Lift), "Gameplay/Pawn.h"));
	CHECK(Contains(Refuse("2 words.blueprint", Lift), "2 words"));
	CHECK(Contains(Refuse("../Door.blueprint", Lift), "inside"));
	CHECK(Contains(Refuse("Door.json", Lift), ".blueprint"));
	CHECK(Contains(Refuse("Door.blueprint", 3), "object"));
	CHECK(Contains(Refuse("Door.blueprint", *ParseJson(R"({ "Parent": "Nobody" })")), "Nobody"));
	REQUIRE(Save("FastLift.blueprint", *ParseJson(R"({ "Parent": "Lift" })"))["Ok"] == true);
	CHECK_FALSE(Refuse("Blueprints/Lift.blueprint", *ParseJson(R"({ "Parent": "FastLift" })")).empty());
	CHECK_FALSE(std::filesystem::exists(Fixture.Project / "Door.blueprint"));
	CHECK_FALSE(std::filesystem::exists(Fixture.Project / "Other"));
	CHECK(Contains(Fixture.Error("GetBlueprint", FJson{{"Path", "Gone.blueprint"}}), "Cannot read"));
	// C++ cannot derive from what is made of nodes.
	CHECK(Contains(Fixture.Error("CreateClass", FJson{{"Name", "Crane"}, {"Parent", "Lift"}}), "Blueprint"));
}

TEST_CASE("The editor makes, opens and saves Blueprints, and a game that plays goes on with what it has")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	Editor.SetGameModule("");
	CHECK_FALSE(Editor.HasCode());
	REQUIRE(Editor.CreateAsset("Door.blueprint"));
	CHECK(Editor.GetBlueprintEditor().GetReference() == "Door.blueprint");
	CHECK(Editor.GetGameplay().GetClasses().Find("Door") != nullptr);
	CHECK(Editor.HasCode());
	// There can be only one class of a name.
	CHECK_FALSE(Editor.CreateAsset("Prefabs/Door.blueprint"));
	CHECK_FALSE(Editor.CreateAsset("Pawn.blueprint"));
	REQUIRE(Editor.CreateAsset("BigDoor.blueprint", "Door.blueprint"));
	const UClass* const Big = Editor.GetGameplay().GetClasses().Find("BigDoor");
	REQUIRE(Big != nullptr);
	CHECK(Big->GetSuperClass()->GetName() == "Door");

	REQUIRE(Editor.OpenAsset("Door.blueprint"));
	FBlueprintEditor& Window = Editor.GetBlueprintEditor();
	Window.GetBlueprint().Variables.push_back({"Width", EValueKind::Float, 2.0f, true, {}});
	const auto HasWidth = [&Editor]
	{ return Editor.GetGameplay().GetClasses().Find("BigDoor")->FindProperty("Width") != nullptr; };
	const nvrhi::TextureHandle Target =
		Fixture.Device->CreateRenderTarget(320, 200, FEditorDesc().TargetFormat, "EditorTest");
	REQUIRE(Target);
	const auto Frames = [&](int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Editor.Frame(1.0 / 60.0, Target);
			Fixture.Device->EndOffscreenFrame();
		}
	};
	REQUIRE(Window.Save());
	Frames(1);
	CHECK(HasWidth());

	REQUIRE(Editor.Play());
	Window.GetBlueprint().Variables.clear();
	Frames(1);
	REQUIRE(Window.Save());
	Frames(1);
	CHECK(HasWidth());
	Editor.Stop();
	CHECK_FALSE(HasWidth());
}
