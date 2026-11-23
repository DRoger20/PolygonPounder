#include <doctest/doctest.h>

#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Platform/Input.h"
#include "Scripting/ScriptHost.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
constexpr uint32 CubeMeshId = 7;

struct FLogLine
{
	ELogVerbosity Verbosity;
	std::string Message;
};

/** A started host with the test scripts loaded, plus everything scripts may touch. */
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
		Assets.Register(EAssetType::Mesh, "builtin:Cube", CubeMeshId);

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
		Scene.GetRegistry().AddComponent<FScriptComponent>(Entity).ClassName = ClassName;
		return Entity;
	}

	glm::vec3 PositionOf(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position;
	}

	int32 CountLog(ELogVerbosity Verbosity, std::string_view Text) const
	{
		return static_cast<int32>(std::count_if(Log.begin(),
												Log.end(),
												[&](const FLogLine& Line) {
													return Line.Verbosity == Verbosity &&
														   Line.Message.find(Text) != std::string::npos;
												}));
	}

	int32 CountErrors() const
	{
		return static_cast<int32>(std::count_if(
			Log.begin(), Log.end(), [](const FLogLine& Line) { return Line.Verbosity <= ELogVerbosity::Error; }));
	}

	void Update(double DeltaSeconds = 1.0 / 60.0) { Host->Update(Scene, DeltaSeconds); }
};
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
	Scene.GetRegistry().GetComponent<FScriptComponent>(Changed).ClassName = "TestScripts.Mover";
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
	CHECK(Scene.GetRegistry().GetComponent<FScriptComponent>(Attached).ClassName == "TestScripts.Counter");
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
	REQUIRE(Scene.SetParent(Scene.CreateEntity("Child A"), Entity));
	REQUIRE(Scene.SetParent(Scene.CreateEntity("Child B"), Entity));
	Scene.CreateEntity("Target");
	const FEntity Config = Scene.CreateEntity("Config");
	Registry.GetComponent<FTransformComponent>(Config).Scale.x = static_cast<float>(EKey::Count);

	// One frame to establish the cursor, then a frame in which A and the left button go down.
	Input.SetCursorPosition(glm::dvec2(97.0, 46.0));
	Input.BeginFrame();
	Input.SetKey(EKey::A, true);
	Input.SetMouseButton(EMouseButton::Left, true);
	Input.SetCursorPosition(glm::dvec2(100.0, 50.0));
	Input.AddScroll(glm::dvec2(0.0, 1.0));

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
	Scene.GetRegistry().AddComponent<FScriptComponent>(Entity).ClassName = "TestScripts.Counter";
	Second->Update(Scene, 0.1);
	CHECK(Second->HasScript(Entity));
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
