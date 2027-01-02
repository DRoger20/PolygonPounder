#include <doctest/doctest.h>

#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/LevelLoader.h"
#include "Core/Log.h"
#include "Core/ProjectTemplate.h"
#include "Core/SaveGameStore.h"
#include "Core/SceneSerializer.h"
#include "Core/WidgetInput.h"
#include "Platform/Input.h"
#include "Scripting/ScriptHost.h"
#include "BuiltSample.h"
#include "TestGameTypes.h"

#if defined(PP_TEST_WITH_PHYSICS)
#include "Physics/PhysicsWorld.h"
#endif
#if defined(PP_TEST_WITH_NAVIGATION)
#include "Navigation/NavigationSystem.h"
#include "Physics/ColliderSurfaces.h"
#endif
#if defined(PP_TEST_WITH_AUDIO)
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace
{
constexpr uint32 CubeMeshId = 7;
constexpr uint32 BrickMaterialId = 9;

struct FLogLine
{
	ELogVerbosity Verbosity;
	std::string Message;
};

/** A started host with the test scripts loaded, plus everything scripts may touch. */
/** A place for saved games, removed afterwards. */
struct FSaveFolder
{
	std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_script_saves";
	FSaveGameStore Store{Path};

	FSaveFolder() { std::filesystem::remove_all(Path); }
	~FSaveFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}
	FSaveFolder(const FSaveFolder&) = delete;
	FSaveFolder& operator=(const FSaveFolder&) = delete;
};

struct FScriptFixture
{
	FTypeRegistry Types;
	FAssetManager Assets{PP_TEST_DATA_DIR};
	FInputState Input;
	FScene Scene;
	std::vector<FLogLine> Log;
	std::unique_ptr<FScriptHost> Host;

	explicit FScriptFixture(bool bLoadTestScripts = true)
	{
		FLog::SetSink([this](ELogVerbosity Verbosity, const char*, const std::string& Message)
					  { Log.push_back({Verbosity, Message}); });
		RegisterEngineTypes(Types);
		RegisterTestGameTypes(Types);
		Assets.Register(EAssetType::Mesh, "builtin:Cube", CubeMeshId);
		Assets.Register(EAssetType::Material, "builtin:Brick", BrickMaterialId);

		FScriptHostDesc Desc;
		Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
		Desc.Types = &Types;
		Desc.Assets = &Assets;
		Desc.Input = &Input;
		Host = FScriptHost::Create(Desc);
		REQUIRE(Host != nullptr);
		if (bLoadTestScripts)
		{
			REQUIRE(Host->LoadAssembly(PP_TEST_SCRIPTS_ASSEMBLY));
		}
	}

	~FScriptFixture()
	{
		Host.reset();
		FLog::SetSink(nullptr);
	}

	FScriptFixture(const FScriptFixture&) = delete;
	FScriptFixture& operator=(const FScriptFixture&) = delete;

	FEntity AddScripted(const char* Name, const char* ClassName)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		Scene.GetRegistry().AddComponent<FScriptComponent>(Entity).Scripts.push_back(FScriptEntry{ClassName, {}});
		return Entity;
	}

	FScriptComponent& ScriptOfComponent(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FScriptComponent>(Entity);
	}

	/** The entity's script entry at Index; the entity must have a Script component with that many entries. */
	FScriptEntry& ScriptOf(FEntity Entity, size_t Index = 0)
	{
		return Scene.GetRegistry().GetComponent<FScriptComponent>(Entity).Scripts.at(Index);
	}

	glm::vec3 PositionOf(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position;
	}

	int32 CountLog(ELogVerbosity Verbosity, std::string_view Text) const
	{
		return static_cast<int32>(
			std::count_if(Log.begin(),
						  Log.end(),
						  [&](const FLogLine& Line)
						  { return Line.Verbosity == Verbosity && Line.Message.find(Text) != std::string::npos; }));
	}

	int32 CountErrors() const
	{
		return static_cast<int32>(std::count_if(
			Log.begin(), Log.end(), [](const FLogLine& Line) { return Line.Verbosity <= ELogVerbosity::Error; }));
	}

	void Update(double DeltaSeconds = 1.0 / 60.0) { Host->Update(Scene, DeltaSeconds); }
};

#if defined(PP_TEST_WITH_AUDIO)
/** An audio engine without an output device: the test mixes with RenderFrames, so playback is deterministic. */
std::unique_ptr<FAudioEngine> MakeManualAudio()
{
	FAudioEngineDesc Desc;
	Desc.bUseDevice = false;
	std::unique_ptr<FAudioEngine> Audio = FAudioEngine::Create(Desc);
	REQUIRE(Audio != nullptr);
	return Audio;
}
#endif
} // namespace

TEST_CASE("Entity handles for C# are never zero for a real entity and round trip")
{
	CHECK(FScriptHost::ToHandle(NullEntity) == 0);
	CHECK(FScriptHost::FromHandle(0).IsNull());
	const FEntity First{0, 0};
	CHECK(FScriptHost::ToHandle(First) != 0);
	CHECK(FScriptHost::FromHandle(FScriptHost::ToHandle(First)) == First);
	const FEntity Later{12345, 77};
	CHECK(FScriptHost::ToHandle(Later) == ((uint64(77) << 32) | 12346u));
	CHECK(FScriptHost::FromHandle(FScriptHost::ToHandle(Later)) == Later);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts start once, then receive fixed updates and updates")
{
	const FEntity Entity = AddScripted("Counted", "TestScripts.Counter");
	Host->FixedUpdate(Scene, 0.02);
	Host->FixedUpdate(Scene, 0.02);
	Update();
	Update();
	Update();
	// Counter: x counts updates, y fixed updates, z starts.
	CHECK(PositionOf(Entity) == glm::vec3(3.0f, 2.0f, 1.0f));
	CHECK(Host->HasScript(Entity));
	CHECK(Host->GetNumScripts() == 1);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "OnDestroy runs once the entity, its component or its class goes away")
{
	const FEntity Removed = AddScripted("Removed", "TestScripts.Counter");
	const FEntity Destroyed = AddScripted("Destroyed", "TestScripts.Counter");
	const FEntity Changed = AddScripted("Changed", "TestScripts.Counter");
	Update();
	CHECK(Host->GetNumScripts() == 3);

	Scene.GetRegistry().RemoveComponent<FScriptComponent>(Removed);
	Scene.DestroyEntity(Destroyed);
	ScriptOf(Changed).ClassName = "TestScripts.Mover";
	Update();
	CHECK_FALSE(Scene.FindEntityByName("Destroyed Removed").IsNull());
	CHECK_FALSE(Scene.FindEntityByName("Destroyed Destroyed").IsNull());
	CHECK_FALSE(Scene.FindEntityByName("Destroyed Changed").IsNull());
	CHECK_FALSE(Host->HasScript(Removed));
	CHECK_FALSE(Host->HasScript(Destroyed));
	CHECK(Host->HasScript(Changed));
	CHECK(Host->GetNumScripts() == 1);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts move entities with the frame time")
{
	const FEntity Entity = AddScripted("Mover", "TestScripts.Mover");
	Update(0.5);
	Update(0.25);
	CHECK(PositionOf(Entity).x == doctest::Approx(1.5f));
}

TEST_CASE_FIXTURE(FScriptFixture, "Script exceptions are logged with the script and entity and others keep running")
{
	const FEntity Thrower = AddScripted("Grumpy", "TestScripts.Thrower");
	const FEntity Counter = AddScripted("Steady", "TestScripts.Counter");
	Update();
	Update();
	CHECK(PositionOf(Counter) == glm::vec3(2.0f, 0.0f, 1.0f));
	CHECK(CountLog(ELogVerbosity::Error, "Script 'TestScripts.Thrower' on Entity 'Grumpy' threw in OnStart") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Start went wrong") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "threw in OnUpdate") == 2);
	CHECK(Host->HasScript(Thrower));
}

TEST_CASE_FIXTURE(FScriptFixture, "A script that destroys its own entity is cleaned up")
{
	const FEntity Entity = AddScripted("Doomed", "TestScripts.SelfDestruct");
	Update();
	CHECK_FALSE(Scene.GetRegistry().IsValid(Entity));
	// Touching the transform after destroying the entity throws inside the script, which is reported.
	CHECK(CountLog(ELogVerbosity::Error, "entity has been destroyed") == 1);
	Update();
	CHECK(Host->GetNumScripts() == 0);
	CHECK_FALSE(Host->HasScript(Entity));
}

TEST_CASE_FIXTURE(FScriptFixture, "Unknown and unusable script classes are reported once each")
{
	const FEntity Entities[] = {
		AddScripted("A", "TestScripts.NotAScript"),
		AddScripted("B", "TestScripts.AbstractScript"),
		AddScripted("C", "TestScripts.NeedsArguments"),
		AddScripted("D", "TestScripts.ThrowingConstructor"),
		AddScripted("E", "Nowhere.Missing"),
		AddScripted("F", ""),
	};
	Update();
	Update();
	Update();
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'TestScripts.NotAScript' on Entity 'A'") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'TestScripts.AbstractScript'") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Cannot create script 'TestScripts.NeedsArguments' on Entity 'C'") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Constructor went wrong") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'Nowhere.Missing'") == 1);
	// An empty class name simply means "no script yet".
	CHECK(CountErrors() == 5);
	for (FEntity Entity : Entities)
	{
		CHECK_FALSE(Host->HasScript(Entity));
	}
	CHECK(Host->GetNumScripts() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts spawn prefabs and new entities")
{
	const FEntity Spawner = AddScripted("Spawner", "TestScripts.Spawner");
	Update();
	CHECK(CountErrors() == 0);
	const std::vector<FEntity>& Children = Scene.GetChildren(Spawner);
	REQUIRE(Children.size() == 2);

	const FEntity Crate = Children[0];
	FRegistry& Registry = Scene.GetRegistry();
	CHECK(Registry.GetComponent<FNameComponent>(Crate).Name == "Crate");
	CHECK(PositionOf(Crate) == glm::vec3(0.0f, 5.0f, 0.0f));
	CHECK(Registry.GetComponent<FRigidBodyComponent>(Crate).Mass == 10.0f);
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Crate).MeshId == CubeMeshId);
	REQUIRE(Scene.GetChildren(Crate).size() == 1);
	CHECK(Registry.GetComponent<FNameComponent>(Scene.GetChildren(Crate)[0]).Name == "Lid");

	const FEntity Child = Children[1];
	CHECK(Registry.GetComponent<FNameComponent>(Child).Name == "Spawned Child");
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Child).MeshId == CubeMeshId);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts attached at runtime start on the next update")
{
	AddScripted("Attacher", "TestScripts.ScriptAttacher");
	Update();
	const FEntity Attached = Scene.FindEntityByName("Attached");
	REQUIRE_FALSE(Attached.IsNull());
	CHECK(Scene.GetRegistry().GetComponent<FScriptComponent>(Attached).Scripts ==
		  std::vector<FScriptEntry>{{"TestScripts.Counter", {}}});
	CHECK_FALSE(Host->HasScript(Attached));
	Update();
	CHECK(Host->HasScript(Attached));
	CHECK(PositionOf(Attached) == glm::vec3(1.0f, 0.0f, 1.0f));
}

TEST_CASE_FIXTURE(FScriptFixture, "Script time follows the host's updates")
{
	const FEntity Entity = AddScripted("Clock", "TestScripts.TimeRecorder");
	Host->FixedUpdate(Scene, 0.02);
	Update(0.25);
	Update(0.5);
	CHECK(PositionOf(Entity) == glm::vec3(0.5f, 0.25f, 1.0f));
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Scale == glm::vec3(0.02f, 0.5f, 1.0f));
}

TEST_CASE_FIXTURE(FScriptFixture, "The whole scripting API works from C#")
{
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Entity = AddScripted("ApiCoverage", "TestScripts.ApiCoverage");
	Registry.AddComponent<FRigidBodyComponent>(Entity);
	Registry.AddComponent<FMeshRendererComponent>(Entity);
	// Parts of models (Scene.Instantiate of Models/Sign.obj) get ids of their own.
	uint32 NextPartId = 100;
	Assets.SetPartLoader(EAssetType::Mesh,
						 [&NextPartId](const std::filesystem::path&, std::string_view) { return NextPartId++; });
	REQUIRE(Scene.SetParent(Scene.CreateEntity("Child A"), Entity));
	REQUIRE(Scene.SetParent(Scene.CreateEntity("Child B"), Entity));
	Assets.SetPartLoader(EAssetType::Animation,
						 [](const std::filesystem::path&, std::string_view Part)
						 { return Part == "Walk" ? 7u : InvalidAssetId; });
	const FEntity Legs = Scene.CreateEntity("Legs");
	const FEntity Feet = Scene.CreateEntity("Feet");
	const FEntity Dancer = Scene.CreateEntity("Dancer");
	REQUIRE(Scene.SetParent(Legs, Dancer));
	REQUIRE(Scene.SetParent(Feet, Legs));
	REQUIRE(Scene.SetParent(Scene.CreateEntity("Hat"), Dancer));
	Registry.AddComponent<FAnimationPlayerComponent>(Feet);
	Scene.CreateEntity("Target");
	const FEntity Config = Scene.CreateEntity("Config");
	Registry.GetComponent<FTransformComponent>(Config).Scale = glm::vec3(static_cast<float>(EKey::Count),
																		 static_cast<float>(EGamepadButton::Count),
																		 static_cast<float>(EGamepadAxis::Count));
#if defined(PP_TEST_WITH_PHYSICS)
	Registry.AddComponent<FColliderComponent>(Entity);
	// Clear of the ground, so the first step does not push or turn it (the hierarchy checks expect no rotation).
	Registry.GetComponent<FTransformComponent>(Entity).Position = glm::vec3(20.0f, 20.0f, 0.0f);
	std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create();
	REQUIRE(World != nullptr);
	const FEntity Ground = Scene.CreateEntity("Ground");
	Registry.GetComponent<FTransformComponent>(Ground).Position = glm::vec3(0.0f, -0.5f, 0.0f);
	Registry.AddComponent<FRigidBodyComponent>(Ground).Type = EBodyType::Static;
	Registry.AddComponent<FColliderComponent>(Ground).HalfExtents = glm::vec3(5.0f, 0.5f, 5.0f);
	World->Step(Scene, 1.0 / 60.0);
	Host->SetPhysics(World.get());
#endif
#if defined(PP_TEST_WITH_NAVIGATION)
	const FEntity NavMesh = Scene.CreateEntity("NavMesh");
	Registry.AddComponent<FNavMeshBoundsComponent>(NavMesh).Size = glm::vec3(20.0f, 4.0f, 20.0f);
	FNavigationDesc NavigationDesc;
	NavigationDesc.Surfaces = MakeColliderSurfaceSource({});
	FNavigationSystem Navigation(NavigationDesc);
	Navigation.Update(Scene, 1.0 / 60.0);
	Host->SetNavigation(&Navigation);
#endif
#if defined(PP_TEST_WITH_AUDIO)
	std::unique_ptr<FAudioEngine> Audio = MakeManualAudio();
	RegisterAudioAssets(Assets, *Audio);
	Registry.AddComponent<FAudioSourceComponent>(Scene.CreateEntity("Speaker")).bLoop = true;
	Host->SetAudio(Audio.get());
#endif

	// Far away from what else there is.
	FLandscapeLibrary Landscapes;
	const FEntity Island = Scene.CreateEntity("Island");
	Registry.AddComponent<FLandscapeComponent>(Island).LandscapeId = Landscapes.Add(FLandscape::MakeFlat({1, 1, 1.0f}));
	Registry.GetComponent<FTransformComponent>(Island).Position = glm::vec3(1000.0f, 12.0f, 0.0f);
	Host->SetLandscapes(&Landscapes);

	FEngineLoop Loop;
	Loop.SetScenePath("Scenes/Coverage.scene.json");
	Host->SetLoop(&Loop);
	FLevelLoader Levels(Types, Assets);
	Host->SetLevels(&Levels);
	const FSaveFolder Saves;
	Host->SetSaveGames(&Saves.Store);

	// One frame to establish the cursor, then a frame in which A and the left button go down.
	Input.SetCursorPosition(glm::dvec2(97.0, 46.0));
	Input.BeginFrame();
	Input.SetKey(EKey::A, true);
	Input.SetMouseButton(EMouseButton::Left, true);
	Input.SetCursorPosition(glm::dvec2(100.0, 50.0));
	Input.AddScroll(glm::dvec2(0.0, 1.0));
	Input.SetGamepadButton(EGamepadButton::DPadLeft, true);
	Input.SetGamepadAxis(EGamepadAxis::LeftX, 0.5f);
	Input.SetGamepadAxis(EGamepadAxis::LeftY, -0.25f);
	Input.SetGamepadAxis(EGamepadAxis::RightX, -1.0f);
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.75f);

	Update(0.25);
	for (const FLogLine& Line : Log)
	{
		if (Line.Message.find("API coverage FAIL") != std::string::npos)
		{
			FAIL_CHECK(Line.Message);
		}
	}
	CHECK(CountLog(ELogVerbosity::Log, "API coverage: PASS") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "API coverage info") == 1);
	CHECK(CountLog(ELogVerbosity::Warning, "API coverage warning") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage error") == 1);
	CHECK(Loop.IsQuitRequested());
	CHECK_FALSE(Loop.IsPaused());
	CHECK(Loop.WantsMouseCapture());
	CHECK(Loop.TakeRequestedScene() == std::optional<std::string>("Prefabs/Crate.prefab.json"));
	Levels.Finish();
	CHECK(Levels.IsPreloaded("Prefabs/Crate.prefab.json"));
	Host->SetLevels(nullptr);
	Host->SetLoop(nullptr);
	Host->SetSaveGames(nullptr);
	Host->SetLandscapes(nullptr);
#if defined(PP_TEST_WITH_PHYSICS)
	// The world goes away before the fixture's host does.
	Host->SetPhysics(nullptr);
#endif
#if defined(PP_TEST_WITH_NAVIGATION)
	Host->SetNavigation(nullptr);
#endif
#if defined(PP_TEST_WITH_AUDIO)
	Host->SetAudio(nullptr);
#endif
}

TEST_CASE_FIXTURE(FScriptFixture,
				  "Scenes and saved games need something that has them, and scripts hear when it is missing")
{
	AddScripted("Runner", "TestScripts.LevelRunner");
	for (const EKey Key : {EKey::N, EKey::R, EKey::S, EKey::L, EKey::P})
	{
		Input.SetKey(Key, true);
	}
	Update();
	CHECK(CountLog(ELogVerbosity::Log, " starts as level 1, kept entity gone") == 1);
	CHECK(CountLog(ELogVerbosity::Warning, "Scene.Load was called, but nothing runs this session") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Next: False") == 1);
	CHECK(CountLog(ELogVerbosity::Warning, "Scene.Preload was called, but nothing runs this session") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Preload: False, 0, 1") == 1);
	CHECK(CountLog(ELogVerbosity::Warning, "Scene.Restart was called, but nothing runs this session") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "SaveGame.Save was called, but this session has no place") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Nothing saved") == 1);
}

TEST_CASE_FIXTURE(FScriptFixture,
				  "A game saved by an older version of a class keeps what still fits, and lets scripts reload")
{
	const FSaveFolder Saves;
	Host->SetSaveGames(&Saves.Store);
	const auto Load = [&](const std::string& Text)
	{
		REQUIRE(Saves.Store.SaveText("Old", Text));
		const FEntity Loader = AddScripted("Loader", "TestScripts.OldSaveLoader");
		Log.clear();
		Update();
		Scene.DestroyEntity(Loader);
	};
	Load(R"({ "Format": "PolygonPounderSave", "Version": 1, "Class": "Whatever", "Values": {
		"Coins": 5, "Health": "full", "Mode": "Impossible", "Times": [1, 2.5], "Names": ["Ann", "Bob"],
		"Bag": { "key": 3 }, "Doors": [ { "Name": "Red", "Gone": 1 } ], "Level": null, "Hidden": 3, "Gone": [] } })");
	CHECK(CountLog(ELogVerbosity::Log, "Old: 5 100 Easy 0 2 0 1  6") == 1);
	for (const std::string Member : {"Health", "Mode", "Times", "Bag"})
	{
		CHECK_MESSAGE(CountLog(ELogVerbosity::Warning,
							   "The game saved in 'Old' has a value for Progress." + Member + " that") == 1,
					  Member);
	}
	CHECK(CountLog(ELogVerbosity::Warning, "") == 4);

	for (const char* Text : {"{ nonsense",
							 "[]",
							 R"({ "Format": "Other", "Version": 1, "Values": {} })",
							 R"({ "Format": "PolygonPounderSave", "Version": 2, "Values": {} })",
							 R"({ "Format": "PolygonPounderSave", "Version": 1 })"})
	{
		CAPTURE(std::string(Text));
		Load(Text);
		CHECK(CountLog(ELogVerbosity::Error, "The game saved in 'Old' cannot be read: ") == 1);
		CHECK(CountLog(ELogVerbosity::Log, "Old: nothing") == 1);
	}

	// Nothing of the script's classes stays behind in the engine.
	Load(R"({ "Format": "PolygonPounderSave", "Version": 1, "Values": { "Doors": [ { "Name": "Red" } ] } })");
	REQUIRE(Host->ReloadAssemblies(Scene));
	CHECK(Host->GetNumUnloadingScriptContexts() == 0);
	Host->SetSaveGames(nullptr);
}

TEST_CASE_FIXTURE(FScriptFixture, "Without input every key and button reads as released")
{
	Host->SetInput(nullptr);
	Input.SetKey(EKey::A, true);
	const FEntity Entity = AddScripted("ApiCoverage", "TestScripts.ApiCoverage");
	const FEntity Config = Scene.CreateEntity("Config");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Config).Scale.x = static_cast<float>(EKey::Count);
	Update(0.25);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage FAIL: key A") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage FAIL: MousePosition") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage FAIL: a gamepad is in use") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage FAIL: DPadLeft") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "API coverage FAIL: sticks") == 1);
	CHECK(Host->HasScript(Entity));
}

TEST_CASE_FIXTURE(FScriptFixture, "DestroyAllScripts runs OnDestroy for every script")
{
	AddScripted("One", "TestScripts.Counter");
	AddScripted("Two", "TestScripts.Counter");
	Update();
	Host->DestroyAllScripts(Scene);
	CHECK(Host->GetNumScripts() == 0);
	CHECK_FALSE(Scene.FindEntityByName("Destroyed One").IsNull());
	CHECK_FALSE(Scene.FindEntityByName("Destroyed Two").IsNull());
	// The components are still there, so the next update creates fresh instances.
	Update();
	CHECK(Host->GetNumScripts() == 2);
}

TEST_CASE("Script classes are found once their assembly is loaded")
{
	FScriptFixture Fixture(false);
	const FEntity Entity = Fixture.AddScripted("Early", "TestScripts.Counter");
	Fixture.Update();
	CHECK_FALSE(Fixture.Host->HasScript(Entity));
	CHECK(Fixture.CountLog(ELogVerbosity::Error, "Unknown script class 'TestScripts.Counter'") == 1);

	CHECK_FALSE(Fixture.Host->LoadAssembly("Missing/Nothing.dll"));
	CHECK(Fixture.CountLog(ELogVerbosity::Error, "Cannot load script assembly") == 1);

	REQUIRE(Fixture.Host->LoadAssembly(PP_TEST_SCRIPTS_ASSEMBLY));
	Fixture.Update();
	CHECK(Fixture.Host->HasScript(Entity));
	CHECK(Fixture.PositionOf(Entity) == glm::vec3(1.0f, 0.0f, 1.0f));
}

TEST_CASE("The host lists the script classes of its loaded assemblies, in order")
{
	FScriptFixture Fixture(false);
	CHECK(Fixture.Host->GetScriptClasses().empty());

	REQUIRE(Fixture.Host->LoadAssembly(PP_TEST_SCRIPTS_ASSEMBLY));
	const std::vector<std::string> Classes = Fixture.Host->GetScriptClasses();
	REQUIRE_FALSE(Classes.empty());
	CHECK(std::is_sorted(Classes.begin(), Classes.end()));
	const auto Has = [&Classes](const char* Name)
	{ return std::find(Classes.begin(), Classes.end(), Name) != Classes.end(); };
	CHECK(Has("TestScripts.Counter"));
	CHECK(Has("TestScripts.FieldHolderChild"));
	// Only what CreateScript accepts: no abstract classes, nothing that is not a script.
	CHECK_FALSE(Has("TestScripts.AbstractScript"));
	CHECK_FALSE(Has("TestScripts.NotAScript"));
	CHECK(Fixture.CountErrors() == 0);
}

TEST_CASE("Only one script host may exist at a time, but hosts can be created again")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FScriptHostDesc Desc;
	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Types = &Types;

	std::unique_ptr<FScriptHost> First = FScriptHost::Create(Desc);
	REQUIRE(First != nullptr);
	CHECK_THROWS([&] { (void)FScriptHost::Create(Desc); }());
	First.reset();

	std::unique_ptr<FScriptHost> Second = FScriptHost::Create(Desc);
	REQUIRE(Second != nullptr);
	REQUIRE(Second->LoadAssembly(PP_TEST_SCRIPTS_ASSEMBLY));
	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Again");
	Scene.GetRegistry().AddComponent<FScriptComponent>(Entity).Scripts.push_back({"TestScripts.Counter", {}});
	Second->Update(Scene, 0.1);
	CHECK(Second->HasScript(Entity));
}

TEST_CASE("A C# project made from the template builds, and its start scene runs its script")
{
	const std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_template_scripts";
	std::filesystem::remove_all(Root);
	const FProjectTemplateResult Created = CreateProjectFromTemplate(Root, "TemplateGame", EProjectLanguage::CSharp);
	REQUIRE_MESSAGE(Created.bSuccess, Created.Error);

	BuildScriptProject(Root, Created.Project.ScriptProject);

	{
		FScriptFixture Fixture(false);
		Fixture.Assets.Register(EAssetType::Mesh, "builtin:Plane", CubeMeshId + 1);
		const std::filesystem::path Assembly = Root / Created.Project.ScriptAssemblies[0];
		CHECK_FALSE(Fixture.Host->IsAssemblyLoaded(Assembly));
		REQUIRE(Fixture.Host->LoadAssembly(Assembly));
		CHECK(Fixture.Host->IsAssemblyLoaded(Assembly));
		CHECK_FALSE(Fixture.Host->IsAssemblyLoaded(Root / "Scripts/bin/Other.dll"));
		CHECK(Fixture.Host->GetScriptClasses() == std::vector<std::string>{"TemplateGame.Spin"});

		const FSceneLoadResult Loaded = FSceneSerializer(Fixture.Types, &Fixture.Assets)
											.LoadFromFile(Fixture.Scene, Root / Created.Project.StartScene);
		REQUIRE(Loaded.bSuccess);
		CHECK(Loaded.Warnings.empty());
		const FEntity Cube = Fixture.Scene.FindEntityByName("Cube");
		REQUIRE(Cube != NullEntity);
		// Half a second at Spin's 45 degrees per second.
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Fixture.Update();
		}
		const glm::quat Rotation = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Cube).Rotation;
		CHECK(glm::degrees(glm::angle(Rotation)) == doctest::Approx(22.5f).epsilon(0.01));
		CHECK(std::abs(glm::axis(Rotation).y) == doctest::Approx(1.0f));
		CHECK(Fixture.CountErrors() == 0);
	}
	std::error_code RemoveError;
	std::filesystem::remove_all(Root, RemoveError);
}

TEST_CASE("Creating a host without the engine assembly fails cleanly")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	FScriptHostDesc Desc;
	Desc.EngineAssemblyDirectory = std::filesystem::temp_directory_path() / "pp_no_managed_here";
	Desc.Types = &Types;
	std::vector<std::string> Errors;
	FLog::SetSink(
		[&Errors](ELogVerbosity Verbosity, const char*, const std::string& Message)
		{
			if (Verbosity <= ELogVerbosity::Error)
			{
				Errors.push_back(Message);
			}
		});
	CHECK(FScriptHost::Create(Desc) == nullptr);
	FLog::SetSink(nullptr);
	REQUIRE(Errors.size() == 1);
	CHECK(Errors[0].find("managed assembly is missing") != std::string::npos);

	Desc.EngineAssemblyDirectory = PP_MANAGED_DIR;
	Desc.Types = nullptr;
	CHECK_THROWS([&] { (void)FScriptHost::Create(Desc); }());
}

TEST_CASE_FIXTURE(FScriptFixture, "The script system drives scripts from the engine loop")
{
	const FEntity Entity = AddScripted("Looped", "TestScripts.Counter");
	FEngineLoop Loop(0.125);
	Loop.AddSystem(std::make_unique<FScriptSystem>(*Host));
	Loop.Tick(Scene, 0.25);
	Loop.Tick(Scene, 0.25);
	// Two frames; 0.5 s of fixed steps at 0.125 s is four steps.
	CHECK(PositionOf(Entity) == glm::vec3(2.0f, 4.0f, 1.0f));
}

namespace
{
const std::string& NameOf(const FScene& Scene, FEntity Entity)
{
	return Scene.GetRegistry().GetComponent<FNameComponent>(Entity).Name;
}
} // namespace

TEST_CASE_FIXTURE(FScriptFixture, "Live script field values are read from the running instances, in entry order")
{
	const FEntity Entity = AddScripted("Clock", "TestScripts.Ticker");
	ScriptOfComponent(Entity).Scripts.push_back(FScriptEntry{"TestScripts.Missing", {}});
	ScriptOfComponent(Entity).Scripts.push_back(FScriptEntry{"TestScripts.Mover", {}});
	ScriptOf(Entity).Fields = {{"Ticks", FDynamicValue(int32(10))}};
	const FEntity Plain = Scene.CreateEntity("Plain");
	CHECK(Host->GetLiveScripts(Scene, Entity).empty());

	Update();
	Update();
	Update();
	const std::vector<FScriptEntry> Live = Host->GetLiveScripts(Scene, Entity);
	// The missing class has no instance, so it is left out.
	REQUIRE(Live.size() == 2);
	CHECK(Live[0].ClassName == "TestScripts.Ticker");
	CHECK(Live[0].Fields == std::vector<FScriptField>{{"Ticks", FDynamicValue(int32(13))},
													  {"State", FDynamicValue(std::string("Ticking"))}});
	CHECK(Live[1].ClassName == "TestScripts.Mover");
	CHECK(Live[1].Fields.empty());
	// The saved entry is untouched.
	CHECK(ScriptOf(Entity).Fields == std::vector<FScriptField>{{"Ticks", FDynamicValue(int32(10))}});
	CHECK(Host->GetLiveScripts(Scene, Plain).empty());
	CHECK(Host->GetLiveScripts(Scene, FEntity{12345, 0}).empty());
}

TEST_CASE_FIXTURE(FScriptFixture, "Saved script field values reach a new instance before OnStart")
{
	const FEntity Target = Scene.CreateEntity("Target");
	const FEntity Entity = AddScripted("Holder", "TestScripts.FieldHolder");
	const glm::quat Aim = glm::angleAxis(0.5f, glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f)));
	ScriptOf(Entity).Fields = {
		{"Armed", FDynamicValue(true)},
		{"Range", FDynamicValue(0.25f)},
		{"Size", FDynamicValue(glm::vec2(3.0f, 4.0f))},
		{"Tint", FDynamicValue(glm::vec3(0.5f, 0.25f, 2.0f))},
		{"Rect", FDynamicValue(glm::vec4(6.0f, 7.0f, 8.0f, 9.0f))},
		{"Aim", FDynamicValue(Aim)},
		{"Label", FDynamicValue(std::string("Caf\xC3\xA9"))},
		{"Target", FDynamicValue(Target)},
		{"Model", FDynamicValue(FAssetRef{EAssetType::Mesh, CubeMeshId})},
		{"Icon", FDynamicValue(FAssetRef{EAssetType::Texture, 5})},
		{"Speed", FDynamicValue(10.0f)},
	};
	Update();

	// Ammo and Mask have no saved values and keep the class's defaults.
	CHECK(NameOf(Scene, Entity) == "True|5|7|0.25|3,4|Caf\xC3\xA9|10|False");
	const FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	CHECK(Transform.Position == glm::vec3(0.5f, 0.25f, 2.0f));
	CHECK(Transform.Rotation == Aim);
	CHECK(Transform.Scale == glm::vec3(6.0f, 7.0f, 8.0f));
	CHECK(NameOf(Scene, Target) == "Targeted by Caf\xC3\xA9");
	const FMeshRendererComponent& Renderer = Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Entity);
	CHECK(Renderer.MeshId == CubeMeshId);
	CHECK(Renderer.TextureId == 5u);
	CHECK(CountLog(ELogVerbosity::Warning, "script field") == 0);
	CHECK(CountErrors() == 0);

	// The values only matter when an instance is created; changing them later changes nothing.
	ScriptOf(Entity).Fields[0].Value = false;
	Update();
	CHECK(NameOf(Scene, Entity).starts_with("True|"));
}

TEST_CASE_FIXTURE(FScriptFixture, "Saved values for missing, retyped or rejecting fields are skipped and logged")
{
	const FEntity Entity = AddScripted("Holder", "TestScripts.FieldHolder");
	ScriptOf(Entity).Fields = {
		{"Missing", FDynamicValue(1.0f)},
		{"Ammo", FDynamicValue(2.0f)},
		{"ReadOnlyValue", FDynamicValue(int32(3))},
		{"GetOnly", FDynamicValue(int32(3))},
		{"PrivateSetter", FDynamicValue(int32(3))},
		{"Unsupported", FDynamicValue(1.0f)},
		{"Mask", FDynamicValue(uint32(11))},
	};
	const FEntity Picky = AddScripted("Picky", "TestScripts.PickyFields");
	ScriptOf(Picky).Fields = {{"Value", FDynamicValue(int32(-1))}};
	const FEntity Accepted = AddScripted("Accepted", "TestScripts.PickyFields");
	ScriptOf(Accepted).Fields = {{"Value", FDynamicValue(int32(4))}};
	Update();

	for (const char* Field : {"Missing", "ReadOnlyValue", "GetOnly", "PrivateSetter", "Unsupported"})
	{
		CAPTURE(Field);
		CHECK(CountLog(ELogVerbosity::Warning, std::string("has no script field '") + Field + "'") == 1);
	}
	CHECK(CountLog(ELogVerbosity::Warning, "Field 'Ammo' of script 'TestScripts.FieldHolder' on Entity 'Holder'") == 1);
	CHECK(CountLog(ELogVerbosity::Warning, "is Int32 but its saved value is Float") == 1);
	// The script still runs, with the values that did apply.
	CHECK(NameOf(Scene, Entity) == "False|5|11|1.5|1,2|Default|3|True");

	CHECK(CountLog(ELogVerbosity::Error, "Cannot set a field of script 'TestScripts.PickyFields'") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Must be positive") == 1);
	CHECK(CountErrors() == 1);
	CHECK(NameOf(Scene, Picky) == "Value 0");
	CHECK(NameOf(Scene, Accepted) == "Value 4");
	CHECK(Host->GetNumScripts() == 3);
}

TEST_CASE_FIXTURE(FScriptFixture, "DescribeScript lists script fields with their defaults, base class first")
{
	const std::optional<std::vector<FScriptField>> Fields = Host->DescribeScript("TestScripts.FieldHolderChild");
	REQUIRE(Fields.has_value());
	std::vector<std::string> Names;
	for (const FScriptField& Field : *Fields)
	{
		Names.push_back(Field.Name);
	}
	CHECK(Names == std::vector<std::string>{"Armed",
											"Ammo",
											"Mask",
											"Range",
											"Size",
											"Tint",
											"Rect",
											"Aim",
											"Label",
											"Target",
											"Icon",
											"Model",
											"Speed",
											"Extra"});
	REQUIRE(Fields->size() == 14);
	const std::vector<FScriptField>& Described = *Fields;
	CHECK(Described[0].Value == FDynamicValue(false));
	CHECK(Described[1].Value == FDynamicValue(int32(5)));
	CHECK(Described[2].Value == FDynamicValue(uint32(7)));
	CHECK(Described[3].Value == FDynamicValue(1.5f));
	CHECK(Described[4].Value == FDynamicValue(glm::vec2(1.0f, 2.0f)));
	CHECK(Described[5].Value == FDynamicValue(glm::vec3(1.0f)));
	CHECK(Described[6].Value == FDynamicValue(glm::vec4(0.0f)));
	CHECK(Described[7].Value == FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
	CHECK(Described[8].Value == FDynamicValue(std::string("Default")));
	CHECK(Described[9].Value == FDynamicValue(NullEntity));
	// An empty asset field reports the asset type [AssetField] declares, or a mesh without one.
	CHECK(Described[10].Value == FDynamicValue(FAssetRef{EAssetType::Texture, InvalidAssetId}));
	CHECK(Described[11].Value == FDynamicValue(FAssetRef{EAssetType::Mesh, InvalidAssetId}));
	CHECK(Described[12].Value == FDynamicValue(3.0f));
	CHECK(Described[13].Value == FDynamicValue(int32(9)));
	// Describing creates no instance the host runs.
	CHECK(Host->GetNumScripts() == 0);
	CHECK(CountErrors() == 0);

	// What an editor does: change a described value, store the list, and a new instance starts with it.
	std::vector<FScriptField> Edited = Described;
	Edited[1].Value = int32(42);
	const FEntity Entity = AddScripted("Edited", "TestScripts.FieldHolderChild");
	ScriptOf(Entity).Fields = Edited;
	Update();
	CHECK(NameOf(Scene, Entity) == "False|42|7|1.5|1,2|Default|3|True");
	CHECK(CountLog(ELogVerbosity::Warning, "script field") == 0);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "DescribeScript fails with a logged reason for classes it cannot create")
{
	CHECK_FALSE(Host->DescribeScript("TestScripts.Nope").has_value());
	CHECK(CountLog(ELogVerbosity::Error, "Cannot describe unknown script class 'TestScripts.Nope'") == 1);
	CHECK_FALSE(Host->DescribeScript("TestScripts.NotAScript").has_value());
	CHECK_FALSE(Host->DescribeScript("").has_value());
	CHECK_FALSE(Host->DescribeScript("TestScripts.ThrowingConstructor").has_value());
	CHECK(CountLog(ELogVerbosity::Error, "Constructor went wrong") == 1);
	CHECK_FALSE(Host->DescribeScript("TestScripts.NeedsArguments").has_value());
	CHECK(CountErrors() == 5);
	// A class without script fields describes as an empty list.
	const std::optional<std::vector<FScriptField>> Counter = Host->DescribeScript("TestScripts.Counter");
	REQUIRE(Counter.has_value());
	CHECK(Counter->empty());
}

TEST_CASE_FIXTURE(FScriptFixture, "Script fields saved in a scene reach the script after loading it")
{
	FScene Authored;
	const FEntity Target = Authored.CreateEntity("Target");
	const FEntity Holder = Authored.CreateEntity("Holder");
	FScriptEntry& Script = Authored.GetRegistry().AddComponent<FScriptComponent>(Holder).Scripts.emplace_back();
	Script.ClassName = "TestScripts.FieldHolder";
	Script.Fields = {{"Label", FDynamicValue(std::string("Loaded"))},
					 {"Target", FDynamicValue(Target)},
					 {"Model", FDynamicValue(FAssetRef{EAssetType::Mesh, CubeMeshId})}};
	const FSceneSerializer Serializer(Types, &Assets);
	const FJson Document = Serializer.SaveScene(Authored);
	CHECK(Document["Entities"][1]["Components"]["Script"]["Scripts"][0]["Fields"]["Model"]["Value"] == "builtin:Cube");

	Scene.CreateEntity("Already here");
	const FSceneLoadResult Result = Serializer.Load(Scene, Document);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	Update();
	CHECK(NameOf(Scene, Result.Entities[0]) == "Targeted by Loaded");
	CHECK(Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Result.Entities[1]).MeshId == CubeMeshId);
	CHECK(CountErrors() == 0);
}
TEST_CASE_FIXTURE(FScriptFixture, "A session's script system connects its physics and cleans up after the session")
{
	AddScripted("One", "TestScripts.Counter");
	const FEntity Probe = AddScripted("Probe", "TestScripts.PhysicsAvailability");
#if defined(PP_TEST_WITH_PHYSICS)
	std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create();
	IPhysicsWorld* Physics = World.get();
#else
	IPhysicsWorld* Physics = nullptr;
#endif
	{
		FEngineLoop Loop;
		FScriptSessionDesc Session;
		Session.Physics = Physics;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Host->GetNumScripts() == 2);
		CHECK(Scene.FindEntityByName("Destroyed One").IsNull());
#if defined(PP_TEST_WITH_PHYSICS)
		CHECK(NameOf(Scene, Probe) == "Has physics");
#endif
	}
	// The session is over: every script got OnDestroy, and the host no longer reaches the session's physics world.
	CHECK(Host->GetNumScripts() == 0);
	CHECK_FALSE(Scene.FindEntityByName("Destroyed One").IsNull());
	const FEntity Later = AddScripted("Later", "TestScripts.PhysicsAvailability");
	Host->FixedUpdate(Scene, 1.0 / 60.0);
	CHECK(NameOf(Scene, Later) == "Cannot read gravity: the game runs without a physics world");
	CHECK(CountErrors() == 0);
	(void)Probe;
}

TEST_CASE_FIXTURE(FScriptFixture, "Application.Quit asks the session's loop to quit, and only warns without a session")
{
	const FEntity Quitter = AddScripted("Quitter", "TestScripts.QuitGame");
	{
		FEngineLoop Loop;
		FScriptSessionDesc Session;
		Session.Loop = &Loop;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));
		CHECK_FALSE(Loop.IsQuitRequested());
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.IsQuitRequested());
		CHECK(NameOf(Scene, Quitter) == "Quit");
	}
	CHECK(CountLog(ELogVerbosity::Warning, "Application.Quit") == 0);

	// The session is over, so nothing would end the game.
	Update();
	CHECK(NameOf(Scene, Quitter) == "Nobody to quit");
	CHECK(CountLog(ELogVerbosity::Warning, "Application.Quit was called, but nothing runs this session") == 1);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "While the game is paused, scripts get OnPausedUpdate and game time stands still")
{
	AddScripted("Clock", "TestScripts.TimeLogger");
	FEngineLoop Loop(0.25);
	FScriptSessionDesc Session;
	Session.Loop = &Loop;
	Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));
	const auto Tick = [&]()
	{
		Log.clear();
		Loop.Tick(Scene, 0.25);
		std::string Messages;
		for (const FLogLine& Line : Log)
		{
			Messages += (Messages.empty() ? "" : "; ") + Line.Message;
		}
		return Messages;
	};
	CHECK(Tick() == "Fixed; Update 0.25 at 0 of 0, frame 0");
	Loop.SetPaused(true);
	CHECK(Tick() == "Paused 0.25 at 0.25 of 0.25, frame 1");
	CHECK(Tick() == "Paused 0.25 at 0.25 of 0.5, frame 2");
	// New scripts start, as they do otherwise.
	AddScripted("Late", "TestScripts.TimeLogger");
	const std::string Late = "Paused 0.25 at 0.25 of 0.75, frame 3";
	CHECK(Tick() == Late + "; " + Late);
	Scene.DestroyEntity(Scene.FindEntityByName("Late"));
	Loop.SetPaused(false);
	CHECK(Tick() == "Fixed; Update 0.25 at 0.25 of 1, frame 4");
	CHECK(Tick() == "Fixed; Update 0.25 at 0.5 of 1.25, frame 5");
}

TEST_CASE_FIXTURE(FScriptFixture, "Application.IsPaused pauses the session's loop, and only warns without a session")
{
	const FEntity Pauser = AddScripted("Pauser", "TestScripts.Pauser");
	{
		FEngineLoop Loop;
		FScriptSessionDesc Session;
		Session.Loop = &Loop;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.IsPaused());
		CHECK(NameOf(Scene, Pauser) == "Paused");
		CHECK(CountErrors() == 0);
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK_FALSE(Loop.IsPaused());
		CHECK(CountLog(ELogVerbosity::Error, "Paused' threw in OnPausedUpdate") == 1);
	}
	CHECK(CountLog(ELogVerbosity::Warning, "Application.IsPaused") == 0);
	Update();
	CHECK(NameOf(Scene, Pauser) == "Nobody to pause");
	CHECK(CountLog(ELogVerbosity::Warning, "Application.IsPaused was set, but nothing runs this session") == 1);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts capture the mouse and let it go, whatever else asks for it")
{
	/** Asks for the mouse, or not, every frame, as the world of a game's C++ code does. */
	class FAskingSystem final : public FSystem
	{
	public:
		explicit FAskingSystem(FEngineLoop& InLoop) : Loop(InLoop) {}
		void OnUpdate(FScene&, double) override { Loop.SetWantsMouseCapture(bAsks); }

		FEngineLoop& Loop;
		bool bAsks = false;
	};
	const FEntity Capturer = AddScripted("Capturer", "TestScripts.MouseCapturer");
	{
		FEngineLoop Loop;
		auto Asking = std::make_unique<FAskingSystem>(Loop);
		FAskingSystem& World = *Asking;
		Loop.AddSystem(std::move(Asking));
		FScriptSessionDesc Session;
		Session.Loop = &Loop;
		Session.Input = &Input;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));

		// Until a script says something, it is the world's to say.
		World.bAsks = true;
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.WantsMouseCapture());
		CHECK(NameOf(Scene, Capturer) == "Captured");
		World.bAsks = false;
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK_FALSE(Loop.WantsMouseCapture());
		CHECK(NameOf(Scene, Capturer) == "Free");

		Input.SetKey(EKey::C, true);
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.WantsMouseCapture());
		Input.BeginFrame();
		Input.SetKey(EKey::C, false);
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.WantsMouseCapture());
		CHECK(NameOf(Scene, Capturer) == "Captured");
		World.bAsks = true;
		Input.SetKey(EKey::F, true);
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK_FALSE(Loop.WantsMouseCapture());
		Input.BeginFrame();
	}
	CHECK(CountLog(ELogVerbosity::Warning, "Input.IsMouseCaptured") == 0);

	// The next session starts over, and without one there is nothing to capture it.
	{
		FEngineLoop Loop;
		FScriptSessionDesc Session;
		Session.Loop = &Loop;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Host, Scene, Session));
		Loop.SetWantsMouseCapture(true);
		Loop.Tick(Scene, 1.0 / 60.0);
		CHECK(Loop.WantsMouseCapture());
	}
	Input.SetKey(EKey::C, true);
	Input.BeginFrame();
	Input.SetKey(EKey::C, false);
	Input.SetKey(EKey::C, true);
	Host->SetInput(&Input);
	Update();
	CHECK(NameOf(Scene, Capturer) == "Free");
	CHECK(CountLog(ELogVerbosity::Warning, "Input.IsMouseCaptured was set, but nothing runs this session") == 1);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts of a button and of what is above it hear what the mouse does to it")
{
	// A menu with a button in it, beside a script that has nothing to do with either.
	const FEntity Menu = AddScripted("Menu", "TestScripts.ButtonLogger");
	AddScripted("Other", "TestScripts.ButtonLogger");
	const FEntity Play = AddScripted("Play", "TestScripts.ButtonLogger");
	REQUIRE(Scene.SetParent(Play, Menu));
	Scene.GetRegistry().AddComponent<FWidgetComponent>(Play).Size = glm::vec2(100.0f);
	Scene.GetRegistry().AddComponent<FButtonComponent>(Play);

	FWidgetInput WidgetInput;
	FWidgetPointer Pointer;
	Pointer.ScreenSize = glm::vec2(1080.0f);
	Pointer.Position = glm::vec2(50.0f);
	Host->SetWidgetInput(&WidgetInput);
	const auto Frame = [&](bool bDown)
	{
		Pointer.bPressed = bDown && !Pointer.bDown;
		Pointer.bReleased = !bDown && Pointer.bDown;
		Pointer.bDown = bDown;
		Log.clear();
		WidgetInput.Update(Scene, Pointer);
		Update();
		std::vector<std::string> Messages;
		for (const FLogLine& Line : Log)
		{
			Messages.push_back(Line.Message);
		}
		return Messages;
	};
	using FLines = std::vector<std::string>;
	CHECK(Frame(false) == FLines{"Play: Hovered Play", "Menu: Hovered Play"});
	CHECK(Frame(true) == FLines{"Play: Pressed Play", "Menu: Pressed Play"});
	CHECK(Frame(false) ==
		  FLines{"Play: Released Play", "Menu: Released Play", "Play: Clicked Play", "Menu: Clicked Play"});
	// Each update is told once, however often the scripts run.
	Log.clear();
	Update();
	CHECK(Log.empty());
	Pointer.Position.reset();
	CHECK(Frame(false) == FLines{"Play: Unhovered Play", "Menu: Unhovered Play"});

	// A script that destroys the button it hears of: the menu still hears of it.
	ScriptOf(Play).ClassName = "TestScripts.DestroyClicked";
	Pointer.Position = glm::vec2(50.0f);
	Frame(false);
	Frame(true);
	CHECK(Frame(false) == FLines{"Menu: Released Play", "Menu: Clicked (gone)"});
	CHECK_FALSE(Scene.GetRegistry().IsValid(Play));

	Host->SetWidgetInput(nullptr);
	CHECK(Frame(true).empty());
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Without a physics world the Physics class throws and no collision callbacks run")
{
	const FEntity Entity = AddScripted("Probe", "TestScripts.PhysicsAvailability");
	AddScripted("Logger", "TestScripts.CollisionLogger");
	Host->FixedUpdate(Scene, 1.0 / 60.0);
	CHECK(NameOf(Scene, Entity) == "Cannot read gravity: the game runs without a physics world");
	CHECK(CountLog(ELogVerbosity::Log, "OnCollision") == 0);
	CHECK(CountErrors() == 0);
}

#if defined(PP_TEST_WITH_PHYSICS)
namespace
{
constexpr double PhysicsStep = 1.0 / 60.0;

/** A script fixture with a physics world the host uses, and helpers to build bodies and run both together. */
struct FPhysicsScriptFixture : FScriptFixture
{
	std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create();

	FPhysicsScriptFixture()
	{
		REQUIRE(World != nullptr);
		Host->SetPhysics(World.get());
	}

	~FPhysicsScriptFixture() { Host->SetPhysics(nullptr); }

	FPhysicsScriptFixture(const FPhysicsScriptFixture&) = delete;
	FPhysicsScriptFixture& operator=(const FPhysicsScriptFixture&) = delete;

	/** A box body; ScriptClass may be null for none. */
	FEntity AddBody(const char* Name,
					const char* ScriptClass,
					EBodyType Type,
					const glm::vec3& Position,
					const glm::vec3& HalfExtents,
					bool bTrigger = false)
	{
		const FEntity Entity = ScriptClass != nullptr ? AddScripted(Name, ScriptClass) : Scene.CreateEntity(Name);
		FRegistry& Registry = Scene.GetRegistry();
		Registry.GetComponent<FTransformComponent>(Entity).Position = Position;
		FRigidBodyComponent& Body = Registry.AddComponent<FRigidBodyComponent>(Entity);
		Body.Type = Type;
		Body.LinearDamping = 0.0f;
		FColliderComponent& Collider = Registry.AddComponent<FColliderComponent>(Entity);
		Collider.HalfExtents = HalfExtents;
		Collider.bIsTrigger = bTrigger;
		return Entity;
	}

	FEntity AddGround(const char* ScriptClass = nullptr)
	{
		return AddBody(
			"Ground", ScriptClass, EBodyType::Static, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(10.0f, 0.5f, 10.0f));
	}

	/** One fixed update the way the engine loop runs it: the physics system, then the script system. */
	void FixedStep(int32 NumSteps = 1)
	{
		for (int32 Index = 0; Index < NumSteps; ++Index)
		{
			World->Step(Scene, PhysicsStep);
			Host->FixedUpdate(Scene, PhysicsStep);
		}
	}
};
} // namespace

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Scripts cast rays, find overlaps, push bodies and change gravity")
{
	AddGround();
	const FEntity Probe =
		AddBody("Probe", "TestScripts.PhysicsProbe", EBodyType::Dynamic, glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.5f));
	FixedStep();

	// The ray starts inside the probe, which it ignores, and lands on the top of the ground.
	CHECK(NameOf(Scene, Probe) == "Hit Ground normal 1 at y = 0 True; near 1");
	CHECK(World->GetGravity() == glm::vec3(0.0f, -9.81f / 2.0f, 0.0f));
	FixedStep();
	// An impulse of 2 on a 1 kg body.
	CHECK(Scene.GetRegistry().GetComponent<FRigidBodyComponent>(Probe).LinearVelocity.z == doctest::Approx(2.0f));
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Scripts make joints and drive them")
{
	AddBody("Frame", nullptr, EBodyType::Static, glm::vec3(0.0f), glm::vec3(0.1f, 1.0f, 0.1f));
	const FEntity Door = AddBody("Door",
								 "TestScripts.DoorOpener",
								 EBodyType::Dynamic,
								 glm::vec3(0.5f, 0.0f, 0.0f),
								 glm::vec3(0.5f, 1.0f, 0.05f));
	FixedStep(20);
	CHECK(NameOf(Scene, Door) == "Door");
	FixedStep(30);
	CHECK(NameOf(Scene, Door) == "Open");
	// Counterclockwise around +Y, from +X to -Z.
	const glm::vec3 Position = Scene.GetRegistry().GetComponent<FTransformComponent>(Door).Position;
	CHECK(glm::distance(Position, glm::vec3(0.0f, 0.0f, -0.5f)) < 0.05f);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Scripts walk and jump with a character")
{
	AddGround();
	// Too high to step on, and too long to jump over.
	AddBody("Crate", nullptr, EBodyType::Static, glm::vec3(4.0f, 0.4f, 0.0f), glm::vec3(2.0f, 0.4f, 1.0f));
	const FEntity Runner = AddScripted("Runner", "TestScripts.Runner");
	FRegistry& Registry = Scene.GetRegistry();
	Registry.GetComponent<FTransformComponent>(Runner).Position = glm::vec3(0.0f, 0.9f, 0.0f);
	FColliderComponent& Collider = Registry.AddComponent<FColliderComponent>(Runner);
	Collider.Shape = EColliderShape::Capsule;
	Collider.HalfExtents = glm::vec3(0.3f, 0.6f, 0.3f);
	Registry.AddComponent<FCharacterComponent>(Runner);

	FixedStep(30);
	CHECK(Registry.GetComponent<FTransformComponent>(Runner).Position.x > 1.0f);
	CHECK(NameOf(Scene, Runner) == "Runner");
	FixedStep(60);
	CHECK(NameOf(Scene, Runner) == "Landed on Crate");
	CHECK(Registry.GetComponent<FTransformComponent>(Runner).Position.y == doctest::Approx(1.7f).epsilon(0.01));
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Collision and trigger callbacks reach the scripts of both entities once")
{
	AddGround("TestScripts.CollisionLogger");
	AddBody("Zone",
			"TestScripts.CollisionLogger",
			EBodyType::Static,
			glm::vec3(0.0f, 3.0f, 0.0f),
			glm::vec3(2.0f, 0.5f, 2.0f),
			true);
	const FEntity Ball = AddBody(
		"Ball", "TestScripts.CollisionLogger", EBodyType::Dynamic, glm::vec3(0.0f, 6.0f, 0.0f), glm::vec3(0.5f));

	int32 LandedAfter = -1;
	for (int32 Index = 0; Index < 180 && LandedAfter < 0; ++Index)
	{
		FixedStep();
		if (CountLog(ELogVerbosity::Log, "Ball OnCollisionEnter Ground") > 0)
		{
			LandedAfter = Index;
		}
	}
	REQUIRE(LandedAfter > 0);
	// The ball fell through the trigger on its way down.
	CHECK(CountLog(ELogVerbosity::Log, "Ball OnTriggerEnter Zone") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Zone OnTriggerEnter Ball") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Ball OnTriggerExit Zone") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Zone OnTriggerExit Ball") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Ground OnCollisionEnter Ball") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "OnCollisionExit") == 0);

	// A script update without a new physics step delivers nothing again.
	Host->FixedUpdate(Scene, PhysicsStep);
	CHECK(CountLog(ELogVerbosity::Log, "Ball OnCollisionEnter Ground") == 1);

	// Lifting the ball off the ground ends the contact.
	Scene.GetRegistry().GetComponent<FTransformComponent>(Ball).Position = glm::vec3(0.0f, 20.0f, 0.0f);
	FixedStep(2);
	CHECK(CountLog(ELogVerbosity::Log, "Ball OnCollisionExit Ground") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Ground OnCollisionExit Ball") == 1);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts hear of animation events below them, and play layers")
{
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Hero = AddScripted("Hero", "TestScripts.AnimationListener");
	const FEntity Model = AddScripted("Model", "TestScripts.AnimationListener");
	REQUIRE(Scene.SetParent(Model, Hero));
	ScriptOf(Model).Fields.push_back({"Wave", FDynamicValue(FAssetRef{EAssetType::Animation, 7})});
	Registry.AddComponent<FAnimationPlayerComponent>(Model);
	FAnimationLayerComponent& Layer = Registry.AddComponent<FAnimationLayerComponent>(Model);
	Layer.Position = 3.0f;
	Layer.bFinished = true;
	Host->Update(Scene, 0.1);
	CHECK(Layer.AnimationId == 7);
	CHECK_FALSE(Layer.bLoop);
	CHECK(Layer.Position == 0.0f);
	CHECK_FALSE(Layer.bFinished);

	Registry.GetComponent<FAnimationPlayerComponent>(Model).Events = {"Sch\xc3\xb6n", "Right"};
	Host->Update(Scene, 0.1);
	Registry.GetComponent<FAnimationPlayerComponent>(Model).Events.clear();
	Host->Update(Scene, 0.1);
	// The first script had named its entity anew when the second one heard of it.
	CHECK(NameOf(Scene, Model) == "Model, Sch\xc3\xb6n from Model, Right from Model, Sch\xc3\xb6n from Model");
	CHECK(CountErrors() == 0);

	// In a paused frame too, and what one throws stops nothing.
	Layer.Events = {"Stop"};
	Host->UpdatePaused(Scene, 0.1);
	CHECK(Layer.AnimationId == InvalidAnimationId);
	CHECK(CountLog(ELogVerbosity::Error, "threw in OnAnimationEvent") == 2);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Scripts read how hard bodies met, and hear of joints that break")
{
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Ground = AddGround();
	const FEntity Top = Scene.CreateEntity("Plate");
	Registry.AddComponent<FColliderComponent>(Top);
	Registry.GetComponent<FTransformComponent>(Top).Position = glm::vec3(0.0f, 1.0f, 0.0f);
	REQUIRE(Scene.SetParent(Top, Ground));
	const FEntity Ball =
		AddBody("Ball", "TestScripts.ImpactReader", EBodyType::Dynamic, glm::vec3(0.0f, 1.6f, 0.0f), glm::vec3(0.5f));
	Registry.GetComponent<FRigidBodyComponent>(Ball).Mass = 2.0f;
	Registry.GetComponent<FRigidBodyComponent>(Ball).LinearVelocity = glm::vec3(0.0f, -5.0f, 0.0f);
	FixedStep(5);
	CHECK(NameOf(Scene, Ball) == "Ball hit Ground's Plate at 1.0, 1 with 5 and 11");

	const FEntity Lamp =
		AddBody("Lamp", "TestScripts.ImpactReader", EBodyType::Dynamic, glm::vec3(5.0f, 5.0f, 0.0f), glm::vec3(0.5f));
	FJointComponent& Joint = Registry.AddComponent<FJointComponent>(Lamp);
	Joint.Type = EJointType::Ball;
	Joint.BreakForce = 5.0f;
	FixedStep(5);
	CHECK(NameOf(Scene, Lamp) == "Lamp, broken True");
	// The script mended it, for good.
	const float Height = Registry.GetComponent<FTransformComponent>(Lamp).Position.y;
	FixedStep(60);
	CHECK(Registry.GetComponent<FTransformComponent>(Lamp).Position.y == doctest::Approx(Height).epsilon(0.01));
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Handlers may destroy entities or throw without stopping other callbacks")
{
	AddGround();
	// A pad that destroys whatever lands on it, under the doomed box only.
	AddBody(
		"Pad", "TestScripts.Destroyer", EBodyType::Static, glm::vec3(-3.0f, 0.25f, 0.0f), glm::vec3(1.0f, 0.25f, 1.0f));
	const FEntity Doomed = AddBody(
		"Doomed", "TestScripts.CollisionLogger", EBodyType::Dynamic, glm::vec3(-3.0f, 1.2f, 0.0f), glm::vec3(0.5f));
	const FEntity Thrower = AddBody(
		"Thrower", "TestScripts.CollisionThrower", EBodyType::Dynamic, glm::vec3(3.0f, 0.7f, 0.0f), glm::vec3(0.5f));
	FixedStep(60);
	Update();

	CHECK_FALSE(Scene.GetRegistry().IsValid(Doomed));
	CHECK(CountLog(ELogVerbosity::Error,
				   "Script 'TestScripts.CollisionThrower' on Entity 'Thrower' threw in "
				   "OnCollisionEnter") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Collision went wrong") == 1);
	CHECK(CountErrors() == 1);
	// The thrower keeps running: its update counter moved.
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Thrower).Scale.x == 2.0f);
}

TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Collisions from steps before the world was attached are not delivered")
{
	AddGround("TestScripts.CollisionLogger");
	AddBody(
		"Resting", "TestScripts.CollisionLogger", EBodyType::Dynamic, glm::vec3(0.0f, 0.49f, 0.0f), glm::vec3(0.5f));
	Host->FixedUpdate(Scene, PhysicsStep);
	Host->SetPhysics(nullptr);
	World->Step(Scene, PhysicsStep);
	World->Step(Scene, PhysicsStep);
	Host->SetPhysics(World.get());
	Host->FixedUpdate(Scene, PhysicsStep);
	CHECK(CountLog(ELogVerbosity::Log, "OnCollisionEnter") == 0);
	CHECK(CountErrors() == 0);
}
#endif
TEST_CASE_FIXTURE(FScriptFixture, "Without an audio engine the Audio class throws")
{
	const FEntity Entity = AddScripted("Probe", "TestScripts.AudioAvailability");
	Update();
	CHECK(NameOf(Scene, Entity) == "Cannot read the master volume: the game runs without audio");
	CHECK(CountErrors() == 0);
}

#if defined(PP_TEST_WITH_AUDIO)
namespace
{
/** A script fixture with a manually mixed audio engine the host uses and the asset manager loads sounds into. */
struct FAudioScriptFixture : FScriptFixture
{
	std::unique_ptr<FAudioEngine> Audio = MakeManualAudio();
	FSoundId Sound = InvalidSoundId;

	FAudioScriptFixture()
	{
		RegisterAudioAssets(Assets, *Audio);
		Sound = Assets.Load(EAssetType::Sound, "Audio/Sine440Stereo.flac");
		REQUIRE(Sound != InvalidSoundId);
		Host->SetAudio(Audio.get());
	}

	~FAudioScriptFixture() { Host->SetAudio(nullptr); }

	FAudioScriptFixture(const FAudioScriptFixture&) = delete;
	FAudioScriptFixture& operator=(const FAudioScriptFixture&) = delete;

	/** Sends a command to an AudioRemote script by renaming its entity, runs an update, and returns the reply. */
	std::string Command(FEntity Remote, const char* Name)
	{
		Scene.GetRegistry().GetComponent<FNameComponent>(Remote).Name = Name;
		Update();
		return NameOf(Scene, Remote);
	}

	/** Mixes Seconds of audio, as a device would while the game runs. */
	void Mix(double Seconds)
	{
		const uint32 Frames = static_cast<uint32>(Seconds * Audio->GetSampleRate());
		std::vector<float> Out(static_cast<size_t>(Frames) * Audio->GetNumChannels());
		Audio->RenderFrames(Out);
	}
};
} // namespace

TEST_CASE_FIXTURE(FAudioScriptFixture, "Scripts play, pause, resume and stop their entity's audio source")
{
	const FEntity Remote = AddScripted("Idle", "TestScripts.AudioRemote");
	FAudioSourceComponent& Source = Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Remote);
	Source.SoundId = Sound;
	Source.bLoop = true;
	Update();

	CHECK(Command(Remote, "Play") == "Play -> True; playing True paused False");
	CHECK(Audio->IsPlaying(Remote));
	Mix(0.1);
	// Scripts read the engine's playback position (which the resampler moves in whole processing chunks).
	const double Played = Audio->GetPlaybackPosition(Remote);
	CHECK(Played > 0.05);
	char Expected[64];
	std::snprintf(Expected, sizeof(Expected), "Position -> %.2f; playing True paused False", Played);
	CHECK(Command(Remote, "Position") == Expected);
	CHECK(Command(Remote, "Pause") == "Pause -> done; playing False paused True");
	CHECK(Audio->IsPaused(Remote));
	Mix(0.1);
	// A paused source keeps its place.
	CHECK(Audio->GetPlaybackPosition(Remote) == Played);
	std::snprintf(Expected, sizeof(Expected), "Position -> %.2f; playing False paused True", Played);
	CHECK(Command(Remote, "Position") == Expected);
	CHECK(Command(Remote, "Resume") == "Resume -> done; playing True paused False");
	CHECK(Command(Remote, "Stop") == "Stop -> done; playing False paused False");
	CHECK_FALSE(Audio->IsPlaying(Remote));
	CHECK(Command(Remote, "Position") == "Position -> 0.00; playing False paused False");

	// A source without a loaded sound cannot play.
	Source.SoundId = InvalidSoundId;
	CHECK(Command(Remote, "Play") == "Play -> False; playing False paused False");
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FAudioScriptFixture, "Scripts play one-shots, read durations and set the master volume")
{
	const FEntity Remote = AddScripted("Idle", "TestScripts.AudioRemote");
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Remote);
	Update();

	CHECK(Command(Remote, "OneShot").starts_with("OneShot -> True;"));
	CHECK(Command(Remote, "OneShotAt").starts_with("OneShotAt -> True;"));
	CHECK(Audio->GetNumActiveVoices() == 2);
	CHECK(Command(Remote, "Duration").starts_with("Duration -> 0.250;"));
	CHECK(Command(Remote, "Volume").starts_with("Volume -> 0.5;"));
	CHECK(Audio->GetMasterVolume() == 0.5f);

	// The one-shots finish after the sound's length and their voices are reclaimed.
	Mix(0.3);
	Audio->Update(Scene, 0.3);
	CHECK(Audio->GetNumActiveVoices() == 0);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FAudioScriptFixture, "Audio calls on entities without an audio source throw, and the script goes on")
{
	const FEntity Silent = AddScripted("Silent", "TestScripts.AudioStarter");
	const FEntity Speaker = AddScripted("Speaker", "TestScripts.AudioStarter");
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Speaker).SoundId = Sound;
	Update();

	CHECK(CountLog(ELogVerbosity::Error, "Cannot play the audio of Entity 'Silent': it has no AudioSource") == 1);
	CHECK(CountErrors() == 1);
	CHECK(NameOf(Scene, Silent) == "Silent");
	CHECK(NameOf(Scene, Speaker) == "Started True");
	CHECK(Audio->IsPlaying(Speaker));
	CHECK(Host->HasScript(Silent));
}
#endif
namespace
{
/** Index of the first log line containing Text, or -1. */
int32 FindLog(const std::vector<FLogLine>& Log, std::string_view Text)
{
	for (size_t Index = 0; Index < Log.size(); ++Index)
	{
		if (Log[Index].Message.find(Text) != std::string::npos)
		{
			return static_cast<int32>(Index);
		}
	}
	return -1;
}
} // namespace

TEST_CASE_FIXTURE(FScriptFixture, "An entity runs several scripts, which receive each event in list order")
{
	const FEntity Entity = AddScripted("Both", "TestScripts.FirstRecorder");
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.SecondRecorder", {}});
	Update();

	CHECK(Host->GetNumScripts(Entity) == 2);
	const int32 FirstStart = FindLog(Log, "Both FirstRecorder OnStart");
	const int32 SecondStart = FindLog(Log, "Both SecondRecorder OnStart");
	const int32 FirstUpdate = FindLog(Log, "Both FirstRecorder OnUpdate");
	const int32 SecondUpdate = FindLog(Log, "Both SecondRecorder OnUpdate");
	REQUIRE(FirstStart >= 0);
	CHECK(FirstStart < SecondStart);
	// Every script starts before any receives its first update.
	CHECK(SecondStart < FirstUpdate);
	CHECK(FirstUpdate < SecondUpdate);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Repeated classes on one entity each get their own instance")
{
	const FEntity Entity = AddScripted("Twice", "TestScripts.Counter");
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.Counter", {}});
	Update();
	Update();
	// Each Counter adds one per update to x and one on start to z.
	CHECK(PositionOf(Entity) == glm::vec3(4.0f, 0.0f, 2.0f));
	CHECK(Host->GetNumScripts(Entity) == 2);
	CHECK(Host->GetNumScripts() == 2);
}

TEST_CASE_FIXTURE(FScriptFixture, "Removing, adding or reordering scripts keeps the other instances running")
{
	const FEntity Entity = AddScripted("Mixed", "TestScripts.FirstRecorder");
	std::vector<FScriptEntry>& Scripts = ScriptOfComponent(Entity).Scripts;
	Scripts.push_back({"TestScripts.SecondRecorder", {}});
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "OnStart") == 2);

	// Removing the first script destroys only its instance.
	ScriptOfComponent(Entity).Scripts.erase(ScriptOfComponent(Entity).Scripts.begin());
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "Mixed FirstRecorder OnDestroy") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "OnDestroy") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "OnStart") == 2);

	// Adding one back starts a new instance; the other keeps running.
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.FirstRecorder", {}});
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "Mixed FirstRecorder OnStart") == 2);
	CHECK(CountLog(ELogVerbosity::Log, "Mixed SecondRecorder OnStart") == 1);

	// Reordering restarts nothing but changes the order of events.
	std::vector<FScriptEntry>& Current = ScriptOfComponent(Entity).Scripts;
	std::swap(Current[0], Current[1]);
	Log.clear();
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "OnStart") == 0);
	CHECK(CountLog(ELogVerbosity::Log, "OnDestroy") == 0);
	CHECK(FindLog(Log, "Mixed FirstRecorder OnUpdate") < FindLog(Log, "Mixed SecondRecorder OnUpdate"));
	CHECK(Host->GetNumScripts(Entity) == 2);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts on one entity find each other with GetScript")
{
	const FEntity Entity = AddScripted("Fighter", "TestScripts.Damager");
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.Health", {}});
	const FEntity Alone = AddScripted("Alone", "TestScripts.Damager");
	Update();
	CHECK(NameOf(Scene, Entity) == "Health 7");
	CHECK(NameOf(Scene, Alone) == "No health");
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "Scripts added and removed from C# take effect in the next update")
{
	const FEntity Entity = AddScripted("Replaced", "TestScripts.SelfReplacer");
	Update();
	CHECK(ScriptOfComponent(Entity).Scripts == std::vector<FScriptEntry>{{"TestScripts.Counter", {}}});
	CHECK(CountLog(ELogVerbosity::Log, "SelfReplacer OnDestroy") == 0);
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "SelfReplacer OnDestroy") == 1);
	// The Counter started and updated once.
	CHECK(PositionOf(Entity) == glm::vec3(1.0f, 0.0f, 1.0f));
	CHECK(Host->GetNumScripts(Entity) == 1);
	CHECK(CountErrors() == 0);
}

TEST_CASE_FIXTURE(FScriptFixture, "An unknown class among several scripts is reported once and the others run")
{
	const FEntity Entity = AddScripted("Partly", "TestScripts.Counter");
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.Nope", {}});
	ScriptOfComponent(Entity).Scripts.push_back({"", {}});
	ScriptOfComponent(Entity).Scripts.push_back({"TestScripts.Counter", {}});
	Update();
	Update();
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'TestScripts.Nope'") == 1);
	CHECK(CountErrors() == 1);
	CHECK(Host->GetNumScripts(Entity) == 2);
	CHECK(PositionOf(Entity) == glm::vec3(4.0f, 0.0f, 2.0f));

	// Loading an assembly retries the class; the running scripts are left alone.
	REQUIRE(Host->LoadAssembly(PP_TEST_SCRIPTS_ASSEMBLY));
	Update();
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'TestScripts.Nope'") == 2);
	CHECK(PositionOf(Entity) == glm::vec3(6.0f, 0.0f, 2.0f));
}

#if defined(PP_TEST_WITH_PHYSICS)
TEST_CASE_FIXTURE(FPhysicsScriptFixture, "Collision callbacks reach every script on the entity")
{
	AddGround();
	const FEntity Ball = AddBody(
		"Ball", "TestScripts.CollisionLogger", EBodyType::Dynamic, glm::vec3(0.0f, 0.6f, 0.0f), glm::vec3(0.5f));
	ScriptOfComponent(Ball).Scripts.push_back({"TestScripts.CollisionLogger", {}});
	for (int32 Index = 0; Index < 60 && CountLog(ELogVerbosity::Log, "Ball OnCollisionEnter Ground") == 0; ++Index)
	{
		FixedStep();
	}
	CHECK(CountLog(ELogVerbosity::Log, "Ball OnCollisionEnter Ground") == 2);
}
#endif
namespace
{
/**
 * A script fixture that also runs the hot reload test assembly from a folder of its own, so a test can replace the

 * * loaded file with another version (as rebuilding a game's scripts does) and reload it.
 */
struct FReloadFixture : FScriptFixture
{
	std::filesystem::path Directory;
	std::filesystem::path Assembly;

	FReloadFixture()
	{
		Directory = std::filesystem::temp_directory_path() /
					("pp_reload_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(Directory);
		Assembly = Directory / "PolygonPounder.ReloadScripts.dll";
		Install(PP_RELOAD_SCRIPTS_V1_DIR);
		REQUIRE(Host->LoadAssembly(Assembly));
	}

	~FReloadFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Directory, Error);
	}

	FReloadFixture(const FReloadFixture&) = delete;
	FReloadFixture& operator=(const FReloadFixture&) = delete;

	/** Copies a version's assembly (and its symbols) over the one the host loaded. Fails if the file is locked. */
	void Install(const std::filesystem::path& VersionDirectory)
	{
		for (const char* File : {"PolygonPounder.ReloadScripts.dll", "PolygonPounder.ReloadScripts.pdb"})
		{
			if (std::filesystem::exists(VersionDirectory / File))
			{
				std::error_code Error;
				std::filesystem::copy_file(VersionDirectory / File,
										   Directory / File,
										   std::filesystem::copy_options::overwrite_existing,
										   Error);
				REQUIRE_MESSAGE(!Error, Error.message());
			}
		}
	}
};
} // namespace

TEST_CASE_FIXTURE(FReloadFixture, "Hot reload replaces scripts with the rebuilt classes and keeps their fields")
{
	const FEntity Entity = AddScripted("Reloading", "ReloadScripts.Reloadable");
	ScriptOf(Entity).Fields = {{"Value", FDynamicValue(int32(10))}, {"Added", FDynamicValue(std::string("saved"))}};
	const FEntity Doomed = AddScripted("Doomed", "ReloadScripts.Doomed");
	const FEntity Counted = AddScripted("Counted", "TestScripts.Counter");
	Update();
	Update();
	CHECK(NameOf(Scene, Entity) == "V1 value 12 private 70");
	// Version 1 has no Added field yet.
	CHECK(CountLog(ELogVerbosity::Warning, "has no script field 'Added'") == 1);

	// Rebuilding the scripts while they run: the loaded file can be overwritten.
	Install(PP_RELOAD_SCRIPTS_V2_DIR);
	REQUIRE(Host->ReloadAssemblies(Scene));
	Update();

	// Value kept the running instance's 12, Added got its saved value, the retyped Speed and the private field start
	// from version 2's initial values, and OnReloaded ran instead of OnStart.
	CHECK(NameOf(Scene, Entity) == "V2 value 12 speed 2 added saved private 8 reloaded True");
	CHECK(CountLog(ELogVerbosity::Warning, "Field 'Speed' of script 'ReloadScripts.Reloadable'") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Reloadable V2 OnReloaded") == 1);
	CHECK(CountLog(ELogVerbosity::Log, "Reloadable V2 OnStart") == 0);
	CHECK(CountLog(ELogVerbosity::Log, "OnDestroy") == 0);

	// A class the new version removed is reported; its entity keeps the entry but runs nothing.
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'ReloadScripts.Doomed'") == 1);
	CHECK_FALSE(Host->HasScript(Doomed));
	CHECK(CountErrors() == 1);

	// Scripts from other assemblies are reloaded too, without starting again: Counter's start count stays 1.
	CHECK(PositionOf(Counted) == glm::vec3(3.0f, 0.0f, 1.0f));
	CHECK(Host->GetNumScripts() == 2);

	// Nothing keeps the old assemblies alive.
	CHECK(Host->GetNumUnloadingScriptContexts() == 0);

	// A second reload of the same version changes nothing visible and releases everything again.
	REQUIRE(Host->ReloadAssemblies(Scene));
	Update();
	CHECK(NameOf(Scene, Entity) == "V2 value 12 speed 2 added saved private 8 reloaded True");
	CHECK(CountLog(ELogVerbosity::Log, "Reloadable V2 OnReloaded") == 2);
	CHECK(Host->GetNumUnloadingScriptContexts() == 0);
}

TEST_CASE_FIXTURE(FReloadFixture, "A reload that cannot load an assembly fails, and the other scripts carry on")
{
	const FEntity Entity = AddScripted("Reloading", "ReloadScripts.Reloadable");
	const FEntity Counted = AddScripted("Counted", "TestScripts.Counter");
	Update();
	std::filesystem::remove(Assembly);

	CHECK_FALSE(Host->ReloadAssemblies(Scene));
	CHECK(CountLog(ELogVerbosity::Error, "Cannot load script assembly") == 1);
	CHECK(CountLog(ELogVerbosity::Error, "Unknown script class 'ReloadScripts.Reloadable'") == 1);
	CHECK_FALSE(Host->HasScript(Entity));
	Update();
	CHECK(PositionOf(Counted) == glm::vec3(2.0f, 0.0f, 1.0f));

	// Once the assembly is back, the next reload brings its scripts back as new instances, which start.
	Install(PP_RELOAD_SCRIPTS_V2_DIR);
	REQUIRE(Host->ReloadAssemblies(Scene));
	Update();
	CHECK(CountLog(ELogVerbosity::Log, "Reloadable V2 OnStart") == 1);
	CHECK(Host->HasScript(Entity));
	CHECK(Host->GetNumUnloadingScriptContexts() == 0);
}

TEST_CASE("Reloading without any script assembly does nothing")
{
	FScriptFixture Fixture(false);
	CHECK(Fixture.Host->ReloadAssemblies(Fixture.Scene));
	CHECK(Fixture.Host->GetNumUnloadingScriptContexts() == 0);
	CHECK(Fixture.CountErrors() == 0);
}
TEST_CASE_FIXTURE(FReloadFixture, "Old script assemblies that something still references are reported as alive")
{
	AddScripted("Leaking", "ReloadScripts.Leaker");
	Update();
	REQUIRE(Host->ReloadAssemblies(Scene));
	// The runtime's ProcessExit event still holds a handler from the old assembly, so it cannot be unloaded.
	CHECK(Host->GetNumUnloadingScriptContexts() == 1);
}