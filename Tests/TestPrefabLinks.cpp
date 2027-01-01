#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Json.h"
#include "Core/Prefab.h"
#include "Core/PrefabLibrary.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
/** A project folder with prefabs, and a scene to put them in. */
struct FPrefabFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_prefab_links";
	FTypeRegistry Types;
	FAssetManager Assets{Root};
	FScene Scene;

	FPrefabFixture()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root / "Prefabs");
		RegisterEngineTypes(Types);
		Assets.Register(EAssetType::Mesh, "builtin:Cube", 5);
		Assets.Register(EAssetType::Mesh, "builtin:Sphere", 6);
	}

	~FPrefabFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	FPrefabFixture(const FPrefabFixture&) = delete;
	FPrefabFixture& operator=(const FPrefabFixture&) = delete;

	static FJson MakeDocument(FJson Entities)
	{
		return FJson{{"Format", "PolygonPounderScene"}, {"Version", 2}, {"Entities", std::move(Entities)}};
	}

	/** Writes a prefab, with a later time than it had before however fast the test is. */
	void Write(const char* Name, FJson::initializer_list_t Entities)
	{
		const std::filesystem::path File = Root / "Prefabs" / Name;
		std::error_code Error;
		const std::filesystem::file_time_type Before = std::filesystem::last_write_time(File, Error);
		REQUIRE(SaveJsonFile(File, MakeDocument(FJson::array(Entities))));
		if (!Error)
		{
			std::filesystem::last_write_time(File, Before + std::chrono::seconds(2));
		}
	}

	/** A goblin with a head and a hand that holds a knife. */
	void WriteGoblin(float Intensity = 3.0f)
	{
		Write("Goblin.json",
			  {{{"Id", 0},
				{"Name", "Goblin"},
				{"Components",
				 {{"Transform", {{"Position", {0, 1, 0}}}},
				  {"PointLight", {{"Intensity", Intensity}}},
				  {"Script",
				   {{"Scripts",
					 FJson::array({FJson{{"Class", "Game.Health"},
										 {"Fields",
										  {{"Max", {{"Type", "Float"}, {"Value", 100.0f}}},
										   {"Armor", {{"Type", "Float"}, {"Value", 5.0f}}}}}}})}}}}}},
			   {{"Id", 1},
				{"Name", "Head"},
				{"Parent", 0},
				{"Components", {{"MeshRenderer", {{"Mesh", "builtin:Sphere"}, {"Roughness", 0.5f}}}}}},
			   {{"Id", 2}, {"Name", "Hand"}, {"Parent", 0}},
			   {{"Id", 4}, {"Name", "Knife"}, {"Parent", 2}, {"Components", {{"MeshRenderer", FJson::object()}}}}});
	}

	FSceneSerializer Serializer() { return FSceneSerializer(Types, &Assets); }

	FSceneLoadResult Load(FJson::initializer_list_t Entities) { return LoadSaved(FJson::array(Entities)); }

	/** Loads what Save gave. */
	FSceneLoadResult LoadSaved(FJson Entities) { return Serializer().Load(Scene, MakeDocument(std::move(Entities))); }

	FJson Save() { return Serializer().SaveScene(Scene)["Entities"]; }

	/** What is saved, loaded into a scene of its own and saved again, which has to be the same. */
	FJson SaveAndCheck()
	{
		const FJson Saved = Save();
		FScene Loaded;
		const FSceneLoadResult Result = Serializer().Load(Loaded, MakeDocument(Saved));
		REQUIRE(Result.bSuccess);
		for (const std::string& Warning : Result.Warnings)
		{
			FAIL_CHECK(Warning);
		}
		CHECK(Loaded.GetRegistry().Num() == Scene.GetRegistry().Num());
		CHECK(WriteJson(Serializer().SaveScene(Loaded)["Entities"]) == WriteJson(Saved));
		return Saved;
	}

	FEntity Find(const std::string& Name, FEntity Below = NullEntity) const
	{
		FEntity Found;
		Scene.GetRegistry().ForEach<FNameComponent>(
			[&](FEntity Entity, const FNameComponent& Component)
			{
				if (Component.Name == Name && Found.IsNull() && (Below.IsNull() || Scene.IsAncestorOf(Below, Entity)))
				{
					Found = Entity;
				}
			});
		return Found;
	}

	template <typename T>
	T& Get(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<T>(Entity);
	}
};

FJson MakeInstance(int32 Id, const char* Prefab)
{
	return FJson{{"Id", Id}, {"Prefab", Prefab}};
}
} // namespace

TEST_CASE_FIXTURE(FPrefabFixture,
				  "Prefabs that another library has read are this one's too, but for those it has itself")
{
	WriteGoblin();
	Write("Rat.json", {{{"Id", 0}, {"Name", "Rat"}}});
	FPrefabLibrary& Prefabs = *Assets.GetPrefabs();
	std::string Error;
	REQUIRE(Prefabs.FindDocument("Prefabs/Rat.json", Error) != nullptr);
	FAssetManager OtherAssets(Root);
	FPrefabLibrary& Other = *OtherAssets.GetPrefabs();
	REQUIRE(Other.FindDocument("Prefabs/Goblin.json", Error) != nullptr);
	Write("Rat.json", {{{"Id", 0}, {"Name", "Large Rat"}}});
	REQUIRE(Other.FindDocument("Prefabs/Rat.json", Error) != nullptr);
	// Without its file it can only be the one that was read.
	std::filesystem::remove(Root / "Prefabs/Goblin.json");
	Prefabs.Adopt(std::move(Other));
	const FJson* const Goblin = Prefabs.FindDocument("Prefabs/Goblin.json", Error);
	REQUIRE(Goblin != nullptr);
	CHECK((*Goblin)["Entities"][0]["Name"] == "Goblin");
	CHECK((*Prefabs.FindDocument("Prefabs/Rat.json", Error))["Entities"][0]["Name"] == "Rat");
}

TEST_CASE_FIXTURE(FPrefabFixture, "An instance of a prefab is its entities, and is saved as what it changes")
{
	WriteGoblin();
	const FSceneLoadResult Result =
		Load({{{"Id", 7},
			   {"Name", "Bob"},
			   {"Prefab", "Prefabs/Goblin.json"},
			   {"Components", {{"Transform", {{"Position", {3, 1, 2}}}}}},
			   {"Parts", {{"1", {{"Components", {{"MeshRenderer", {{"Roughness", 0.25f}}}}}}}}}}});
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	REQUIRE(Result.Roots.size() == 1);
	CHECK(Result.References == std::vector<std::string>{"7", "7/1", "7/2", "7/4"});
	const FEntity Bob = Result.Roots.front();
	CHECK(Get<FNameComponent>(Bob).Name == "Bob");
	CHECK(Get<FTransformComponent>(Bob).Position == glm::vec3(3.0f, 1.0f, 2.0f));
	CHECK(Get<FPointLightComponent>(Bob).Intensity == 3.0f);
	const FEntity Head = Find("Head");
	CHECK(Scene.GetParent(Head) == Bob);
	CHECK(Get<FMeshRendererComponent>(Head).MeshId == 6);
	CHECK(Get<FMeshRendererComponent>(Head).Roughness == 0.25f);
	CHECK(FindPrefabInstance(Scene, Head) == Bob);
	CHECK(GetPrefabOf(Scene, Head) == "Prefabs/Goblin.json");

	FJson Saved = SaveAndCheck();
	REQUIRE(Saved.size() == 1);
	CHECK(Saved[0]["Id"] == 7);
	CHECK(Saved[0]["Name"] == "Bob");
	CHECK(Saved[0]["Prefab"] == "Prefabs/Goblin.json");
	CHECK(Saved[0]["Components"].size() == 1);
	CHECK(Saved[0]["Components"]["Transform"].size() == 2);
	REQUIRE(Saved[0]["Parts"].size() == 1);
	CHECK(Saved[0]["Parts"]["1"] == FJson{{"Components", {{"MeshRenderer", {{"Roughness", 0.25f}}}}}});

	// A value that is the prefab's again is no change.
	Get<FMeshRendererComponent>(Head).Roughness = 0.5f;
	Get<FPointLightComponent>(Bob).Intensity = 8.0f;
	Saved = SaveAndCheck();
	CHECK_FALSE(Saved[0].contains("Parts"));
	CHECK(Saved[0]["Components"]["PointLight"] == FJson{{"Intensity", 8.0f}});

	// For the inspector, where it stands is none either.
	CHECK(Serializer().GetPrefabChanges(Scene, Bob) == FJson{{"Components", {{"PointLight", {{"Intensity", 8.0f}}}}}});
	CHECK(Serializer().GetPrefabChanges(Scene, Head).empty());
	CHECK(Serializer().GetPrefabChanges(Scene, Scene.CreateEntity("Alone")).empty());
}

TEST_CASE_FIXTURE(FPrefabFixture, "A change of a prefab reaches its instances, but not what they change themselves")
{
	WriteGoblin();
	Load({MakeInstance(0, "Prefabs/Goblin.json"), MakeInstance(1, "Prefabs/Goblin.json")});
	const std::vector<FEntity> Roots = Scene.GetRoots();
	REQUIRE(Roots.size() == 2);
	Get<FPointLightComponent>(Roots[1]).Intensity = 1.0f;
	Get<FMeshRendererComponent>(Find("Knife", Roots[0])).MeshId = 5;
	const FJson Saved = Save();
	FPrefabLibrary& Prefabs = *Assets.GetPrefabs();
	CHECK_FALSE(Prefabs.HaveFilesChanged());

	WriteGoblin(20.0f);
	CHECK(Prefabs.HaveFilesChanged());
	// Until it is refreshed, the library has what the scene was made of.
	CHECK(WriteJson(Save()) == WriteJson(Saved));
	Prefabs.Refresh(Types);
	CHECK_FALSE(Prefabs.HaveFilesChanged());

	Scene = FScene();
	LoadSaved(Saved);
	const std::vector<FEntity> After = Scene.GetRoots();
	REQUIRE(After.size() == 2);
	CHECK(Get<FPointLightComponent>(After[0]).Intensity == 20.0f);
	CHECK(Get<FPointLightComponent>(After[1]).Intensity == 1.0f);
	CHECK(Get<FMeshRendererComponent>(Find("Knife", After[0])).MeshId == 5);

	// A file that is no prefab any more, or gone, changes nothing.
	Write("Goblin.json", {});
	CHECK(Prefabs.HaveFilesChanged());
	Prefabs.Refresh(Types);
	CHECK_FALSE(Prefabs.HaveFilesChanged());
	Scene = FScene();
	CHECK(LoadSaved(Saved).Warnings.empty());
	CHECK(Scene.GetRegistry().Num() == 8);
	std::filesystem::remove(Root / "Prefabs" / "Goblin.json");
	CHECK_FALSE(Prefabs.HaveFilesChanged());
	CHECK(WriteJson(Save()) == WriteJson(Saved));
}

TEST_CASE_FIXTURE(FPrefabFixture, "Instances keep what was removed from them, added to them and moved in them")
{
	WriteGoblin();
	Load({MakeInstance(0, "Prefabs/Goblin.json"), {{"Id", 1}, {"Name", "Table"}}});
	const FEntity Goblin = Find("Goblin");
	const FEntity Table = Find("Table");
	FRegistry& Registry = Scene.GetRegistry();
	Registry.RemoveComponent<FPointLightComponent>(Goblin);
	Registry.AddComponent<FPointLightComponent>(Find("Head"));
	Scene.DestroyEntity(Find("Hand"));
	const FEntity Hat = Scene.CreateEntity("Hat");
	Scene.SetParent(Hat, Find("Head"));
	Registry.AddComponent<FJointComponent>(Table).Connected = Find("Head");
	Registry.AddComponent<FJointComponent>(Goblin).Connected = Table;
	AssignDocumentIds(Scene);

	const FJson Saved = SaveAndCheck();
	REQUIRE(Saved.size() == 3);
	CHECK(Saved[0]["RemovedComponents"] == FJson::array({"PointLight"}));
	// The knife went with the hand.
	CHECK(Saved[0]["RemovedParts"] == FJson::array({"2"}));
	CHECK(Saved[0]["Parts"]["1"]["Components"].contains("PointLight"));
	CHECK(Saved[0]["Components"]["Joint"]["Connected"] == 1);
	CHECK(Saved[1]["Name"] == "Hat");
	CHECK(Saved[1]["Parent"] == "0/1");
	CHECK(Saved[2]["Components"]["Joint"]["Connected"] == "0/1");

	Scene = FScene();
	CHECK(LoadSaved(Saved).Warnings.empty());
	CHECK(Scene.GetParent(Find("Hat")) == Find("Head"));
	CHECK(Get<FJointComponent>(Find("Table")).Connected == Find("Head"));
	CHECK_FALSE(Scene.GetRegistry().HasComponent<FPointLightComponent>(Find("Goblin")));
	CHECK(Find("Knife").IsNull());
}

TEST_CASE_FIXTURE(FPrefabFixture, "Parts can be moved within an instance, out of it and back to the root")
{
	WriteGoblin();
	Load({MakeInstance(0, "Prefabs/Goblin.json"), {{"Id", 1}, {"Name", "Table"}}});
	REQUIRE(Scene.SetParent(Find("Knife"), Find("Head")));
	// What held it can go then.
	Scene.DestroyEntity(Find("Hand"));
	FJson Saved = SaveAndCheck();
	CHECK(Saved[0]["Parts"]["4"] == FJson{{"Parent", "0/1"}});
	CHECK(Saved[0]["RemovedParts"] == FJson::array({"2"}));

	REQUIRE(Scene.SetParent(Find("Knife"), Find("Table")));
	Saved = SaveAndCheck();
	CHECK(Saved[0]["Parts"]["4"] == FJson{{"Parent", 1}});

	REQUIRE(Scene.SetParent(Find("Knife"), NullEntity));
	Saved = SaveAndCheck();
	CHECK(Saved[0]["Parts"]["4"]["Parent"].is_null());
	Scene = FScene();
	CHECK(LoadSaved(Saved).Roots.size() == 3);
	CHECK(Scene.GetParent(Find("Knife")).IsNull());

	// Without its instance it is an entity like any other.
	Scene.DestroyEntity(Find("Goblin"));
	CHECK(FindPrefabInstance(Scene, Find("Knife")).IsNull());
	Saved = SaveAndCheck();
	CHECK(Saved.size() == 2);
	CHECK(Saved[0]["Name"] == "Knife");
	CHECK(Saved[0]["Components"].contains("MeshRenderer"));
}

TEST_CASE_FIXTURE(FPrefabFixture, "Prefabs have instances of others in them, and are variants of them")
{
	WriteGoblin();
	// The camp changes one of its two goblins; the chief is a goblin that shines more.
	Write("Camp.json",
		  {{{"Id", 0}, {"Name", "Camp"}},
		   {{"Id", 3}, {"Name", "Guard"}, {"Parent", 0}, {"Prefab", "Prefabs/Goblin.json"}},
		   {{"Id", 5},
			{"Name", "Cook"},
			{"Parent", 0},
			{"Prefab", "Prefabs/Goblin.json"},
			{"Parts", {{"4", {{"Name", "Spoon"}}}}}}});
	Write("Chief.json",
		  {{{"Id", 9},
			{"Name", "Chief"},
			{"Prefab", "Prefabs/Goblin.json"},
			{"Components", {{"PointLight", {{"Intensity", 50.0f}}}}}},
		   {{"Id", 10}, {"Name", "Crown"}, {"Parent", "9/1"}}});
	const FSceneLoadResult Result = Load({MakeInstance(0, "Prefabs/Camp.json"), MakeInstance(1, "Prefabs/Chief.json")});
	CHECK(Result.Warnings.empty());
	CHECK(Scene.GetRegistry().Num() == 9 + 5);
	const FEntity Camp = Find("Camp");
	const FEntity Chief = Find("Chief");
	CHECK(FindPrefabInstance(Scene, Find("Spoon")) == Camp);
	CHECK(GetPrefabOf(Scene, Find("Spoon")) == "Prefabs/Camp.json");
	CHECK(FindPrefabInstance(Scene, Find("Crown")) == Chief);
	CHECK(GetPrefabOf(Scene, Chief) == "Prefabs/Chief.json");
	CHECK(Get<FPointLightComponent>(Chief).Intensity == 50.0f);

	FJson Saved = SaveAndCheck();
	CHECK(Saved.size() == 2);
	CHECK_FALSE(Saved[0].contains("Parts"));
	CHECK_FALSE(Saved[1].contains("Parts"));

	// Changes of parts of an instance in the prefab go by both their names.
	Get<FMeshRendererComponent>(Find("Spoon")).Metallic = 1.0f;
	Get<FMeshRendererComponent>(Find("Head", Chief)).Metallic = 1.0f;
	Saved = SaveAndCheck();
	CHECK(Saved[0]["Parts"] == FJson{{"5/4", {{"Components", {{"MeshRenderer", {{"Metallic", 1.0f}}}}}}}});
	CHECK(Saved[1]["Parts"] == FJson{{"9/1", {{"Components", {{"MeshRenderer", {{"Metallic", 1.0f}}}}}}}});

	// Without the link to the camp, its goblins are instances of their own, with what the camp and the scene changed.
	REQUIRE(BreakPrefabLink(Scene, Camp));
	CHECK_FALSE(BreakPrefabLink(Scene, Camp));
	CHECK(FindPrefabInstance(Scene, Camp).IsNull());
	const FEntity Cook = Find("Cook");
	CHECK(FindPrefabInstance(Scene, Find("Spoon")) == Cook);
	AssignDocumentIds(Scene);
	Saved = SaveAndCheck();
	REQUIRE(Saved.size() == 4);
	CHECK(Saved[2]["Prefab"] == "Prefabs/Goblin.json");
	CHECK(Saved[2]["Parts"]["4"] == FJson{{"Components", {{"MeshRenderer", {{"Metallic", 1.0f}}}}}, {"Name", "Spoon"}});
	// The chief is a goblin still when it is no chief any more.
	REQUIRE(BreakPrefabLink(Scene, Chief));
	CHECK(GetPrefabOf(Scene, Chief) == "Prefabs/Goblin.json");
	Saved = SaveAndCheck();
	REQUIRE(Saved.size() == 5);
	CHECK(Saved[3]["Components"]["PointLight"]["Intensity"] == 50.0f);
	CHECK(Saved[4]["Parent"] == std::to_string(Saved[3]["Id"].get<int64>()) + "/1");
}

TEST_CASE_FIXTURE(FPrefabFixture, "Scripts of instances are saved field by field unless the list changes")
{
	WriteGoblin();
	Load({MakeInstance(0, "Prefabs/Goblin.json")});
	std::vector<FScriptEntry>* Scripts = &Get<FScriptComponent>(Find("Goblin")).Scripts;
	REQUIRE(Scripts->size() == 1);
	REQUIRE(Scripts->front().Fields.size() == 2);
	Scripts->front().Fields[0].Value = 50.0f;
	Scripts->front().Fields.pop_back();
	FJson Saved = SaveAndCheck();
	const FJson Changes = Saved[0]["Components"]["Script"]["Scripts"];
	CHECK(Changes == FJson{{"Game.Health", {{"Max", {{"Type", "Float"}, {"Value", 50.0f}}}, {"Armor", nullptr}}}});

	// Another script, and the list is the instance's own.
	Scripts->push_back({"Game.Patrol", {}});
	Saved = SaveAndCheck();
	CHECK(Saved[0]["Components"]["Script"]["Scripts"].is_array());

	// Changes for a script that the prefab has no more are left out, and so is what makes no sense.
	Scene = FScene();
	const FSceneLoadResult Result =
		Load({{{"Id", 0},
			   {"Prefab", "Prefabs/Goblin.json"},
			   {"Components", {{"Script", {{"Scripts", {{"Game.Magic", FJson::object()}, {"Game.Health", 5}}}}}}}}});
	REQUIRE(Result.Warnings.size() == 2);
	CHECK(Result.Warnings[0].find("Game.Magic is not in the prefab") != std::string::npos);
	CHECK(Result.Warnings[1].find("must be an object") != std::string::npos);
	CHECK(Get<FScriptComponent>(Find("Goblin")).Scripts.front().Fields.size() == 2);
	// Elsewhere a list of scripts is a list.
	Scene = FScene();
	CHECK(Load({{{"Id", 0}, {"Components", {{"Script", {{"Scripts", FJson::object()}}}}}}}).Warnings.size() == 1);
}

TEST_CASE_FIXTURE(FPrefabFixture, "An instance whose prefab is missing keeps what the document says of it")
{
	const FJson Entry = {
		{"Id", 4},
		{"Name", "Bob"},
		{"Prefab", "Prefabs/Goblin.json"},
		{"Components", {{"Transform", {{"Position", {3.0f, 1.0f, 2.0f}}}}, {"PointLight", {{"Intensity", 9.0f}}}}},
		{"Parts", {{"1", {{"Components", {{"MeshRenderer", {{"Mesh", "builtin:Cube"}}}}}}}}}};
	const FJson Child = {{"Id", 5}, {"Name", "Hat"}, {"Parent", "4/1"}};
	const FSceneLoadResult Result = Load({Entry, Child});
	REQUIRE(Result.bSuccess);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0].find("cannot make an instance of \"Prefabs/Goblin.json\"") != std::string::npos);
	const FEntity Bob = Find("Bob");
	CHECK(Get<FTransformComponent>(Bob).Position == glm::vec3(3.0f, 1.0f, 2.0f));
	CHECK_FALSE(Scene.GetRegistry().HasComponent<FPointLightComponent>(Bob));
	CHECK(Scene.GetParent(Find("Hat")) == Bob);
	CHECK(GetPrefabOf(Scene, Bob) == "Prefabs/Goblin.json");

	// It can be moved and renamed meanwhile.
	Get<FTransformComponent>(Bob).Position.x = 8.0f;
	Get<FNameComponent>(Bob).Name = "Rob";
	const FJson Saved = Save();
	CHECK(Saved[0]["Name"] == "Rob");
	CHECK(Saved[0]["Parts"] == Entry["Parts"]);
	CHECK(Saved[0]["Components"]["PointLight"] == Entry["Components"]["PointLight"]);
	CHECK(Saved[0]["Components"]["Transform"]["Position"][0] == 8.0f);

	// The prefab is back, in a scene that an editor keeps with raw ids of assets too.
	const FSceneSerializer Raw(Types, nullptr, Assets.GetPrefabs());
	const FJson Snapshot = Raw.SaveScene(Scene);
	WriteGoblin();
	FPrefabLibrary& Prefabs = *Assets.GetPrefabs();
	CHECK(Prefabs.HaveFilesChanged());
	Prefabs.Refresh(Types);
	CHECK_FALSE(Prefabs.HaveFilesChanged());
	Scene = FScene();
	CHECK(Raw.Load(Scene, Snapshot).Warnings.empty());
	CHECK(Get<FPointLightComponent>(Find("Rob")).Intensity == 9.0f);
	CHECK(Get<FMeshRendererComponent>(Find("Head")).MeshId == 5);

	// What is no path in the project, or no prefab, is the same.
	Write("Two.json", {{{"Id", 0}}, {{"Id", 1}}});
	Scene = FScene();
	const FSceneLoadResult Odd =
		Load({MakeInstance(0, "../Outside.json"), MakeInstance(1, "Prefabs/Two.json"), {{"Id", 2}, {"Prefab", 12}}});
	REQUIRE(Odd.Warnings.size() == 3);
	CHECK(Odd.Warnings[0].find("not a path inside the project") != std::string::npos);
	CHECK(Odd.Warnings[1].find("one entity at its root") != std::string::npos);
	CHECK(Scene.GetRegistry().Num() == 3);
	CHECK(Save()[0]["Prefab"] == "../Outside.json");
}

TEST_CASE_FIXTURE(FPrefabFixture, "A prefab that has an instance of itself in it is made without that one")
{
	Write("A.json", {{{"Id", 0}, {"Name", "A"}}, {{"Id", 1}, {"Parent", 0}, {"Prefab", "Prefabs/B.json"}}});
	Write("B.json", {{{"Id", 0}, {"Name", "B"}}, {{"Id", 1}, {"Parent", 0}, {"Prefab", "Prefabs/A.json"}}});
	const FSceneLoadResult Result = Load({MakeInstance(0, "Prefabs/A.json")});
	REQUIRE(Result.bSuccess);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0].find("it is in itself") != std::string::npos);
	CHECK(Scene.GetRegistry().Num() == 3);
	const FJson Saved = Save();
	CHECK(Saved.size() == 1);
	CHECK(Saved[0]["Prefab"] == "Prefabs/A.json");

	FPrefabLibrary& Prefabs = *Assets.GetPrefabs();
	std::string Error;
	const std::unique_ptr<FPrefabBaseline> A = Prefabs.MakeBaseline(
		MakeDocument(FJson::array({MakeInstance(0, "Prefabs/B.json")})), "Prefabs/A.json", Types, Error);
	REQUIRE(A != nullptr);
	CHECK(A->bContainsItself);
	WriteGoblin();
	const FPrefabBaseline* const Goblin = Prefabs.FindBaseline("Prefabs/Goblin.json", Types);
	REQUIRE(Goblin != nullptr);
	CHECK_FALSE(Goblin->bContainsItself);
	CHECK(Goblin->RootId == 0);
	CHECK(Goblin->NextId == 5);
	CHECK(Goblin->Parts == std::vector<std::string>{"1", "2", "4"});
}

TEST_CASE_FIXTURE(FPrefabFixture, "Entities keep their ids in a scene's file, and no id is used again")
{
	REQUIRE(Load({{{"Id", 12}, {"Name", "A"}}, {{"Id", 3}, {"Name", "B"}}, {{"Name", "C"}}}).bSuccess);
	Scene.CreateEntity("D");
	AssignDocumentIds(Scene);
	FJson Saved = Save();
	CHECK(Saved[0]["Id"] == 12);
	CHECK(Saved[1]["Id"] == 3);
	CHECK(Saved[2]["Id"] == 13);
	CHECK(Saved[3]["Id"] == 14);

	Scene.DestroyEntity(Find("D"));
	const std::filesystem::path File = Root / "Main.scene.json";
	REQUIRE(Serializer().SaveSceneToFile(Scene, File));
	std::optional<FJson> Written = LoadJsonFile(File);
	REQUIRE(Written.has_value());
	CHECK((*Written)["NextId"] == 15);
	FScene Loaded;
	REQUIRE(Serializer().LoadFromFile(Loaded, File).bSuccess);
	CHECK(Loaded.GetNextDocumentId() == 15);

	// It is only said where it is not clear from the entities.
	Scene = FScene();
	Scene.CreateEntity("E");
	AssignDocumentIds(Scene);
	REQUIRE(Serializer().SaveSceneToFile(Scene, File));
	Written = LoadJsonFile(File);
	CHECK_FALSE(Written->contains("NextId"));

	// What is added to a scene gets new ones.
	REQUIRE(Load({{{"Id", 0}, {"Name", "F"}}}).bSuccess);
	AssignDocumentIds(Scene);
	Saved = Save();
	CHECK(Saved[0]["Id"] == 0);
	CHECK(Saved[1]["Id"] == 1);
}

TEST_CASE_FIXTURE(FPrefabFixture, "Parts of instances are saved on their own, and without a library as plain entities")
{
	WriteGoblin();
	Load({MakeInstance(0, "Prefabs/Goblin.json")});
	const FEntity Goblin = Find("Goblin");
	const FEntity Hand = Find("Hand");
	const FJson Copy = Serializer().SaveEntities(Scene, {&Hand, 1})["Entities"];
	REQUIRE(Copy.size() == 2);
	CHECK_FALSE(Copy[0].contains("Prefab"));
	CHECK_FALSE(Copy[0].contains("Parent"));
	CHECK(Copy[1]["Name"] == "Knife");

	const FJson Plain = FSceneSerializer(Types).SaveEntities(Scene, {&Goblin, 1})["Entities"];
	REQUIRE(Plain.size() == 4);
	CHECK(Plain[0]["Components"].contains("PointLight"));
	CHECK(Plain[1]["Parent"] == 0);

	// Nor can there be instances without one.
	FScene Other;
	const FSceneLoadResult Result =
		FSceneSerializer(Types).Load(Other, MakeDocument(FJson::array({MakeInstance(0, "Prefabs/Goblin.json")})));
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0].find("no project") != std::string::npos);
}

TEST_CASE_FIXTURE(FPrefabFixture, "Problems with what an instance changes are told, once for each prefab")
{
	Write("Odd.json",
		  {{{"Id", 0}, {"Name", "Odd"}, {"Components", {{"NoSuchThing", FJson::object()}}}},
		   {{"Id", 1}, {"Name", "Part"}, {"Parent", 0}}});
	const FSceneLoadResult Result = Load(
		{MakeInstance(0, "Prefabs/Odd.json"),
		 {{"Id", 1},
		  {"Prefab", "Prefabs/Odd.json"},
		  {"RemovedComponents", {"Transform", "Nothing", 5}},
		  {"Parts",
		   {{"8", FJson::object()}, {"1", {{"Parent", 77}, {"Components", {{"MeshRenderer", {{"Oops", 1}}}}}}}}},
		  {"RemovedParts", FJson::array({"9"})}},
		 {{"Id", 2}, {"Prefab", "Prefabs/Odd.json"}, {"RemovedComponents", 1}, {"Parts", 1}, {"RemovedParts", 1}}});
	REQUIRE(Result.bSuccess);
	CHECK(Scene.GetRegistry().Num() == 6);
	const auto Count = [&Result](const char* Text)
	{
		return std::count_if(Result.Warnings.begin(),
							 Result.Warnings.end(),
							 [Text](const std::string& Warning) { return Warning.find(Text) != std::string::npos; });
	};
	CHECK(Count("NoSuchThing") == 1);
	CHECK(Count("no component that can be removed") == 3);
	CHECK(Count("no part \"8\" any more") == 1);
	CHECK(Count("no part \"9\" any more") == 1);
	CHECK(Count("part \"1\": \"Parent\" is not the Id") == 1);
	CHECK(Count("Oops") == 1);
	CHECK(Count("\"RemovedComponents\" must be") == 1);
	CHECK(Count("\"Parts\" must be") == 1);
	CHECK(Count("\"RemovedParts\" must be") == 1);
	CHECK(Result.Warnings.size() == 11);
}

TEST_CASE_FIXTURE(FPrefabFixture, "The document for a prefab file is an instance that stands where the prefab does")
{
	WriteGoblin();
	FPrefabLibrary& Prefabs = *Assets.GetPrefabs();
	const std::optional<FJson> Document = MakeInstanceDocument(Types, Prefabs, Root / "Prefabs" / "Goblin.json");
	REQUIRE(Document.has_value());
	const FJson& Entity = (*Document)["Entities"][0];
	CHECK(Entity["Name"] == "Goblin");
	CHECK(Entity["Prefab"] == "Prefabs/Goblin.json");
	CHECK(Entity["Components"]["Transform"]["Position"] == FJson::array({0.0f, 1.0f, 0.0f}));
	CHECK_FALSE(Entity["Components"]["Transform"].contains("Scale"));

	// No others can be linked.
	Write("Two.json", {{{"Id", 0}}, {{"Id", 1}}});
	CHECK_FALSE(MakeInstanceDocument(Types, Prefabs, Root / "Prefabs" / "Two.json"));
	CHECK_FALSE(MakeInstanceDocument(Types, Prefabs, Root / "Prefabs" / "None.json"));
	CHECK_FALSE(MakeInstanceDocument(Types, Prefabs, Root / "Models" / "Ship.obj"));
	CHECK_FALSE(MakeInstanceDocument(Types, Prefabs, Root.parent_path() / "Outside.json"));
	CHECK_FALSE(Prefabs.GetReference(Root));
}
