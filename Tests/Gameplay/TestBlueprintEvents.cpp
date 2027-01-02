#include "../LogCapture.h"
#include "BlueprintFixture.h"
#include "Core/SaveGameStore.h"
#include "Core/WidgetInput.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{
/** Nodes that add Text and a space to the variable Log, when FirstId is entered. Takes three ids. */
std::string MakeNote(uint32 FirstId, const std::string& Text)
{
	const auto Id = [FirstId](uint32 Offset) { return std::to_string(FirstId + Offset); };
	return R"({ "Id": )" + Id(0) + R"(, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": ")" + Id(1) +
		   R"(" } }, { "Id": )" + Id(1) + R"(, "Type": "Append", "Inputs": { "A": ")" + Id(2) +
		   R"(" }, "Values": { "B": ")" + Text + R"( " } }, { "Id": )" + Id(2) +
		   R"(, "Type": "GetVariable", "Variable": "Log" })";
}

/** The same, with what another node gives in place of Text. */
std::string MakeNoteOf(uint32 FirstId, const std::string& Link)
{
	const auto Id = [FirstId](uint32 Offset) { return std::to_string(FirstId + Offset); };
	return R"({ "Id": )" + Id(0) + R"(, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": ")" + Id(1) +
		   R"(" } }, { "Id": )" + Id(1) + R"(, "Type": "FormatText", "Inputs": { "A": ")" + Id(2) + R"(", "B": ")" +
		   Link + R"(" }, "Values": { "Text": "{A}{B} " } }, { "Id": )" + Id(2) +
		   R"(, "Type": "GetVariable", "Variable": "Log" })";
}

constexpr const char* LogVariable = R"([{ "Name": "Log", "Type": "String" }])";
} // namespace

TEST_CASE("A Blueprint hears of what happens to its actor, after the C++ class it derives from")
{
	FBlueprintFixture Fixture;
	Fixture.Add("Watcher",
				R"({ "Parent": "TestActor", "Variables": )" + std::string(LogVariable) + R"(, "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "101" }, )" +
					MakeNote(101, "begin") + R"(,
		{ "Id": 2, "Type": "Hit", "Then": "111" }, )" +
					MakeNoteOf(111, "2.Speed") + R"(,
		{ "Id": 3, "Type": "EndHit", "Then": "121" }, )" +
					MakeNoteOf(121, "3.Other") + R"(,
		{ "Id": 4, "Type": "BeginOverlap", "Then": "131" }, )" +
					MakeNoteOf(131, "4.Other") + R"(,
		{ "Id": 5, "Type": "EndOverlap", "Then": "141" }, )" +
					MakeNote(141, "out") + R"(,
		{ "Id": 6, "Type": "JointBroken", "Then": "151" }, )" +
					MakeNoteOf(151, "6.Joint") + R"(,
		{ "Id": 7, "Type": "AnimationEvent", "Then": "161" }, )" +
					MakeNoteOf(161, "7.Name") + R"(,
		{ "Id": 8, "Type": "AnimationEvent", "Name": "Step", "Then": "171" }, )" +
					MakeNoteOf(171, "8.Model") + R"(,
		{ "Id": 9, "Type": "EndPlay", "Then": "10" },
		{ "Id": 10, "Type": "Print", "Values": { "Text": "The end" } }
	] })");
	const FEntity Watcher = Fixture.AddActor("Watcher", "Watcher");
	const FEntity Wall = Fixture.Scene.CreateEntity("Wall");
	FAnimationPlayerComponent& Player = Fixture.Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Watcher);
	Player.Events = {"Step", "Land"};
	Fixture.Start();
	Fixture.Tick();
	const std::vector<std::string> Events = TakeGameplayEvents();
	CHECK(std::find(Events.begin(), Events.end(), "Watcher BeginPlay") != Events.end());
	CHECK(Fixture.Get<std::string>(Watcher, "Log") == "begin Step Watcher Land ");
	Fixture.Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Watcher).Events.clear();

	FCollisionEvent Hit;
	Hit.Type = ECollisionEventType::Begin;
	Hit.EntityA = Wall;
	Hit.EntityB = Watcher;
	Hit.Speed = 3.0f;
	Fixture.Physics.Step({Hit}, {{Wall, Watcher, Wall}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(Fixture.Get<std::string>(Watcher, "Log") == "begin Step Watcher Land 3 Wall ");
	Hit.Type = ECollisionEventType::End;
	Fixture.Physics.Step({Hit});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	Hit.Type = ECollisionEventType::Begin;
	Hit.bTrigger = true;
	Fixture.Physics.Step({Hit});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	Hit.Type = ECollisionEventType::End;
	Fixture.Physics.Step({Hit});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(Fixture.Get<std::string>(Watcher, "Log") == "begin Step Watcher Land 3 Wall Wall Wall out ");

	FScopedLogCapture Log(ELogVerbosity::Log);
	Fixture.World->GetActor(Watcher)->Destroy();
	CHECK(Log.Count("The end") == 1);
}

TEST_CASE("A Blueprint ticks when it has something to do then, whatever its C++ class says")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph("Ticker",
					 R"([{ "Name": "Seconds", "Type": "Float" }])",
					 R"([{ "Id": 1, "Type": "Tick", "Then": "2" },
						 { "Id": 2, "Type": "SetVariable", "Variable": "Seconds", "Inputs": { "Value": "3" } },
						 { "Id": 3, "Type": "Add", "Inputs": { "A": "4", "B": "1" } },
						 { "Id": 4, "Type": "GetVariable", "Variable": "Seconds" }])");
	Fixture.Add("Health", R"({ "Parent": "ActorComponent", "Variables": [{ "Name": "Ticks", "Type": "Int" }], "Nodes": [
		{ "Id": 1, "Type": "Tick", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Ticks", "Inputs": { "Value": "3" } },
		{ "Id": 3, "Type": "AddInt", "Inputs": { "A": "4" }, "Values": { "B": 1 } },
		{ "Id": 4, "Type": "GetVariable", "Variable": "Ticks" }] })");
	const FEntity Entity = Fixture.AddEntity("Ticker", {{"Ticker", {}}, {"Health", {}}});
	Fixture.Start();
	Fixture.Tick(0.25);
	Fixture.Tick(0.5);
	Fixture.TickPaused(1.0);
	CHECK(Fixture.Get<float>(Entity, "Seconds") == doctest::Approx(0.75f));
	const UActorComponent* const Health =
		Fixture.World->GetActor(Entity)->FindComponentByClass(Fixture.Classes.Find("Health"));
	REQUIRE(Health != nullptr);
	CHECK(std::get<int32>(Health->GetClass()->FindProperty("Ticks")->Get(*Health)) == 2);
}

TEST_CASE("Entities give a Blueprint's editable variables values of their own")
{
	FBlueprintFixture Fixture;
	const FBlueprintClass& Lamp =
		Fixture.Add("Lamp", R"({ "Parent": "TestActor", "Defaults": { "Speed": 4, "Angles": [0, 90, 0], "Mask": 3 },
			"Variables": [
				{ "Name": "Power", "Type": "Float", "Default": 60, "Editable": true, "Description": "In watts" },
				{ "Name": "Hidden", "Type": "Int", "Default": 7 }] })");
	const FEntity Plain = Fixture.AddActor("Plain", "Lamp");
	const FEntity Bright = Fixture.AddEntity("Bright", {{"Lamp", {{"Power", 100.0f}, {"Speed", 9.0f}, {"Hidden", 1}}}});
	FScopedLogCapture Log;
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Get<float>(Plain, "Power") == 60.0f);
	CHECK(Fixture.Get<float>(Bright, "Power") == 100.0f);
	// A variable that is not editable keeps its value, with a warning.
	CHECK(Fixture.Get<int32>(Bright, "Hidden") == 7);
	CHECK(Log.Count("Hidden") == 1);
	// The Defaults are the class's, and the entity's own come after them.
	CHECK(Fixture.Get(Plain)->Speed == 4.0f);
	CHECK(Fixture.Get(Plain)->Mask == 3u);
	CHECK(Fixture.Get(Plain)->Angles == FRotator(0.0f, 90.0f, 0.0f));
	CHECK(Fixture.Get(Bright)->Speed == 9.0f);

	// The inspector sees what it would of a class in C++.
	const std::optional<std::vector<FScriptField>> Fields = Fixture.Classes.Describe("Lamp");
	REQUIRE(Fields.has_value());
	CHECK(Fields->back().Name == "Power");
	CHECK(std::get<float>(Fields->back().Value) == 60.0f);
	CHECK(Lamp.GetClass().FindProperty("Power")->Description == "In watts");
}

TEST_CASE("Blueprints call the functions of C++ classes, and read and set their properties")
{
	FBlueprintFixture Fixture;
	Fixture.Add("Mover", R"({ "Parent": "TestActor", "Variables": [{ "Name": "Distance", "Type": "Float" },
			{ "Name": "Label", "Type": "String" }], "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "Call", "Class": "Actor", "Function": "SetActorLocation", "Values": { "Location": [1, 2, 3] }, "Then": "3" },
		{ "Id": 3, "Type": "Call", "Class": "Actor", "Function": "AddActorWorldOffset", "Values": { "Offset": [0, 1, 0] }, "Then": "4" },
		{ "Id": 4, "Type": "Call", "Class": "Actor", "Function": "SetName", "Inputs": { "Target": "5" },
			"Values": { "Name": "Painted" }, "Then": "6" },
		{ "Id": 5, "Type": "FindActor", "Values": { "Name": "Wall" } },
		{ "Id": 6, "Type": "SetVariable", "Variable": "Distance", "Inputs": { "Value": "7" }, "Then": "9" },
		{ "Id": 7, "Type": "Call", "Class": "Actor", "Function": "GetDistanceTo", "Inputs": { "Other": "8" } },
		{ "Id": 8, "Type": "FindActor", "Values": { "Name": "Painted" } },
		{ "Id": 9, "Type": "SetVariable", "Variable": "Speed", "Inputs": { "Value": "10" }, "Then": "11" },
		{ "Id": 10, "Type": "GetVariable", "Class": "TestActor", "Variable": "Count", "Inputs": { "Target": "12" } },
		{ "Id": 11, "Type": "SetVariable", "Class": "TestActor", "Variable": "Title", "Inputs": { "Target": "12" },
			"Values": { "Value": "Mine" }, "Then": "13" },
		{ "Id": 12, "Type": "FindActor", "Values": { "Name": "Other" } },
		{ "Id": 13, "Type": "SetVariable", "Variable": "Label", "Inputs": { "Value": "14" } },
		{ "Id": 14, "Type": "Call", "Class": "Actor", "Function": "GetName" }] })");
	const FEntity Mover = Fixture.AddActor("Mover", "Mover");
	const FEntity Wall = Fixture.Scene.CreateEntity("Wall");
	const FEntity Other = Fixture.AddEntity("Other", {{"TestActor", {{"Count", 12}}}});
	Fixture.Start();
	Fixture.Tick();
	CheckNear(Fixture.World->GetActor(Mover)->GetActorLocation(), FVector(1.0f, 3.0f, 3.0f));
	CHECK(Fixture.World->GetActor(Wall)->GetName() == "Painted");
	CHECK(Fixture.Get<float>(Mover, "Distance") == doctest::Approx(std::sqrt(19.0f)));
	CHECK(Fixture.Get(Mover)->Speed == 12.0f);
	CHECK(Fixture.Get(Other)->Title == "Mine");
	CHECK(Fixture.Get<std::string>(Mover, "Label") == "Mover");
}

TEST_CASE("Blueprints call each other, derive from each other, and answer for what they derive from")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph(
		"Enemy",
		R"([{ "Name": "Health", "Type": "Int", "Default": 10, "Editable": true }, { "Name": "Log", "Type": "String" }])",
		R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "101" }, )" +
			MakeNote(101, "enemy") + R"(,
		{ "Id": 2, "Type": "CustomEvent", "Name": "Hurt", "Parameters": [{ "Name": "Damage", "Type": "Int" }], "Then": "3" },
		{ "Id": 3, "Type": "SetVariable", "Variable": "Health", "Inputs": { "Value": "4" } },
		{ "Id": 4, "Type": "SubtractInt", "Inputs": { "A": "5", "B": "2.Damage" } },
		{ "Id": 5, "Type": "GetVariable", "Variable": "Health" }])");
	Fixture.Add("Boss",
				R"({ "Parent": "Enemy", "Defaults": { "Health": 100 }, "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "CallParent", "Event": "BeginPlay", "Then": "101" }, )" +
					MakeNote(101, "boss") + R"(,
		{ "Id": 3, "Type": "CustomEvent", "Name": "Hurt", "Parameters": [{ "Name": "Damage", "Type": "Int" }], "Then": "4" },
		{ "Id": 4, "Type": "CallParent", "Event": "Hurt", "Inputs": { "Damage": "5" } },
		{ "Id": 5, "Type": "DivideInt", "Inputs": { "A": "3.Damage" }, "Values": { "B": 2 } }] })");
	Fixture.AddGraph("Player", R"([{ "Name": "Bosses", "Type": "Int" }])", R"([
		{ "Id": 1, "Type": "CustomEvent", "Name": "Strike", "Then": "2" },
		{ "Id": 2, "Type": "ForEachActor", "Class": "Enemy", "Then": { "Body": "3" } },
		{ "Id": 3, "Type": "Call", "Class": "Enemy", "Function": "Hurt", "Inputs": { "Target": "2.Actor" },
			"Values": { "Damage": 4 }, "Then": "4" },
		{ "Id": 4, "Type": "Cast", "Class": "Boss", "Inputs": { "Actor": "2.Actor" }, "Then": "5" },
		{ "Id": 5, "Type": "SetVariable", "Variable": "Bosses", "Inputs": { "Value": "6" } },
		{ "Id": 6, "Type": "AddInt", "Inputs": { "A": "7" }, "Values": { "B": 1 } },
		{ "Id": 7, "Type": "GetVariable", "Variable": "Bosses" }])");
	const FEntity Enemy = Fixture.AddActor("Enemy", "Enemy");
	const FEntity Boss = Fixture.AddActor("Boss", "Boss");
	const FEntity Player = Fixture.AddActor("Player", "Player");
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Get<std::string>(Enemy, "Log") == "enemy ");
	CHECK(Fixture.Get<std::string>(Boss, "Log") == "enemy boss ");
	CHECK(Fixture.Get<int32>(Boss, "Health") == 100);
	CHECK(Fixture.World->GetActor(Player)->GetBlueprint()->CallEvent("Strike", {}));
	CHECK(Fixture.Get<int32>(Enemy, "Health") == 6);
	CHECK(Fixture.Get<int32>(Boss, "Health") == 98);
	CHECK(Fixture.Get<int32>(Player, "Bosses") == 1);
}

TEST_CASE("A Blueprint answers what its C++ class asks of it")
{
	FBlueprintFixture Fixture;
	Fixture.Add("Hero",
				R"({ "Parent": "Pawn", "Variables": )" + std::string(LogVariable) + R"(, "Nodes": [
		{ "Id": 1, "Type": "NativeEvent", "Name": "ReceivePossessed", "Then": "101" }, )" +
					MakeNote(101, "possessed") + R"(,
		{ "Id": 2, "Type": "NativeEvent", "Name": "ReceiveUnPossessed", "Then": "111" }, )" +
					MakeNote(111, "left") + "] }");
	const FEntity Entity = Fixture.AddActor("Hero", "Hero");
	Fixture.Start();
	Fixture.Tick();
	AController* const Controller = Fixture.World->SpawnActor<ATestAIController>();
	APawn* const Hero = Cast<APawn>(Fixture.World->GetActor(Entity));
	REQUIRE(Hero != nullptr);
	Controller->Possess(Hero);
	Controller->UnPossess();
	CHECK(Fixture.Get<std::string>(Entity, "Log") == "possessed left ");
	// One without a Blueprint is asked in vain, and nothing happens.
	APawn* const Plain = Fixture.World->SpawnActor<ATestPawn>();
	Controller->Possess(Plain);
	CHECK(Controller->GetPawn() == Plain);
}

TEST_CASE("A C++ class gives Blueprints its functions, events and properties")
{
	FBlueprintFixture Fixture;
	const UClass* const Door = Fixture.Classes.Find("TestDoor");
	REQUIRE(Door != nullptr);
	const FClassFunction* const Open = Door->FindFunction("Open");
	REQUIRE(Open != nullptr);
	CHECK(Open->Description == "Opens it that far, and says so.");
	CHECK(Open->HasFlag(EClassFunctionFlags::Callable));
	CHECK_FALSE(Open->HasFlag(EClassFunctionFlags::Pure));
	REQUIRE(Open->Parameters.size() == 3);
	CHECK(Open->Parameters[0].Default == FDynamicValue(90.0f));
	CHECK(Open->Parameters[1].Name == "Loud");
	CHECK(Open->Parameters[1].Default == FDynamicValue(true));
	CHECK(Open->Parameters[2].Type == FValueType(EValueKind::Vector));
	CHECK(Door->FindFunction("Describe")->Parameters[0].Type == FValueType(EValueKind::Actor));
	CHECK(Door->FindFunction("Describe")->HasFlag(EClassFunctionFlags::Pure));
	CHECK(Door->FindFunction("Close") == nullptr);
	CHECK(Door->FindFunction("SetActorLocation") != nullptr);
	CHECK(Door->FindProperty("Angle")->CanBlueprintsRead());
	CHECK_FALSE(Door->FindProperty("Angle")->CanBlueprintsWrite());
	CHECK(Door->FindProperty("Locked")->CanBlueprintsWrite());
	CHECK_FALSE(Door->FindProperty("Secret")->CanBlueprintsRead());

	// The class is abstract, as it is for Blueprints only.
	Fixture.Add("Gate",
				R"({ "Parent": "TestDoor", "Variables": [{ "Name": "Log", "Type": "String" },
			{ "Name": "Opened", "Type": "Bool" }], "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "Call", "Function": "Open", "Values": { "Degrees": 45 }, "Then": "3" },
		{ "Id": 3, "Type": "SetVariable", "Variable": "Opened", "Inputs": { "Value": "2.Result" }, "Then": "4" },
		{ "Id": 4, "Type": "ListAdd", "Variable": "Visitors", "Values": { "Item": "again" }, "Then": "121" }, )" +
					MakeNoteOf(121, "5") + R"(,
		{ "Id": 5, "Type": "Call", "Function": "Describe", "Inputs": { "Words": "6" } },
		{ "Id": 6, "Type": "ListGet", "Variable": "Visitors" },
		{ "Id": 7, "Type": "NativeEvent", "Name": "OnOpened", "Then": "101" }, )" +
					MakeNoteOf(101, "7.By") + R"(,
		{ "Id": 8, "Type": "NativeEvent", "Name": "OnOpened", "Then": "111" }, )" +
					MakeNoteOf(111, "8.Degrees") + "] }");
	const FEntity Gate = Fixture.AddActor("Gate", "Gate");
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Get<bool>(Gate, "Opened"));
	CHECK(Fixture.Get<std::string>(Gate, "Log") == "Gate 45 Nobody again ");
	CHECK(static_cast<const ATestDoor*>(Fixture.World->GetActor(Gate))->Visitors == TArray<FString>{"again"});
	// What C++ alone may change cannot be set.
	std::string Problem;
	const FBlueprint Empty = MakeBlueprint(R"({ "Parent": "TestDoor" })");
	CHECK_FALSE(FindBlueprintVariable(Empty, {}, "Angle", Fixture.MakeContext("X"), Problem)->bCanSet);
	CHECK_FALSE(FindBlueprintVariable(Empty, {}, "Secret", Fixture.MakeContext("X"), Problem).has_value());
	CHECK_FALSE(Problem.empty());
}

TEST_CASE("The player's input reaches the Blueprint of the pawn that the player controls")
{
	FBlueprintFixture Fixture;
	Fixture.Desc.PlayerInput.Actions = {{"Jump", "Space"}};
	Fixture.Desc.PlayerInput.Axes = {{"MoveForward", "W", 2.0f}};
	Fixture.Desc.GameMode = "Rules";
	Fixture.Add("Hero",
				R"({ "Parent": "Pawn", "Defaults": { "AutoPossessPlayer": true },
			"Variables": [{ "Name": "Log", "Type": "String" }, { "Name": "Forward", "Type": "Float" }], "Nodes": [
		{ "Id": 1, "Type": "InputAction", "Action": "Jump", "Then": { "Pressed": "101", "Released": "111" } }, )" +
					MakeNote(101, "jump") + ", " + MakeNote(111, "land") + R"(,
		{ "Id": 2, "Type": "InputAxis", "Axis": "MoveForward", "Then": "3" },
		{ "Id": 3, "Type": "SetVariable", "Variable": "Forward", "Inputs": { "Value": "2.Value" } },
		{ "Id": 4, "Type": "InputKey", "Key": "Escape", "WhenPaused": "Yes", "Then": { "Pressed": "121" } }, )" +
					MakeNote(121, "menu") + "] }");
	Fixture.Add("Rules", R"({ "Parent": "GameModeBase" })");
	const FEntity Hero = Fixture.AddActor("Hero", "Hero");
	// The same Blueprint without the player.
	const FEntity Other = Fixture.AddEntity("Other", {{"Hero", {{"AutoPossessPlayer", false}}}});
	Fixture.Start();
	Fixture.Tick();
	const auto Press = [&Fixture](EKey Key, bool bDown)
	{
		Fixture.Input.BeginFrame();
		Fixture.Input.SetKey(Key, bDown);
	};
	Press(EKey::Space, true);
	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Tick();
	CHECK(Fixture.Get<std::string>(Hero, "Log") == "jump ");
	CHECK(Fixture.Get<float>(Hero, "Forward") == 2.0f);
	CHECK(Fixture.Get<std::string>(Other, "Log").empty());
	CHECK(Fixture.Get<float>(Other, "Forward") == 0.0f);
	Press(EKey::Space, false);
	Fixture.Tick();
	CHECK(Fixture.Get<std::string>(Hero, "Log") == "jump land ");
	// While the game is paused, only what says so.
	Press(EKey::Space, true);
	Fixture.Input.SetKey(EKey::Escape, true);
	Fixture.TickPaused();
	CHECK(Fixture.Get<std::string>(Hero, "Log") == "jump land menu ");
}

TEST_CASE("Blueprints change the components of entities, and make and remove actors")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph("Lamp",
					 R"([{ "Name": "Made", "Type": "Actor" }, { "Name": "Before", "Type": "Float" },
			{ "Name": "Had", "Type": "Bool", "Default": true }, { "Name": "Kind", "Type": "String" }])",
					 R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Before", "Inputs": { "Value": "3" }, "Then": "4" },
		{ "Id": 3, "Type": "GetComponentValue", "Component": "PointLight", "Property": "Intensity" },
		{ "Id": 4, "Type": "SetComponentValue", "Component": "PointLight", "Property": "Intensity", "Values": { "Value": 7 }, "Then": "5" },
		{ "Id": 5, "Type": "SetComponentValue", "Component": "PointLight", "Property": "Color", "Values": { "Value": [1, 0, 0] }, "Then": "6" },
		{ "Id": 6, "Type": "SetVariable", "Variable": "Had", "Inputs": { "Value": "7" }, "Then": "8" },
		{ "Id": 7, "Type": "HasComponent", "Component": "RigidBody" },
		{ "Id": 8, "Type": "AddComponent", "Component": "RigidBody", "Then": "9" },
		{ "Id": 9, "Type": "SetComponentValue", "Component": "RigidBody", "Property": "Type", "Values": { "Value": "Kinematic" }, "Then": "10" },
		{ "Id": 10, "Type": "RemoveComponent", "Component": "Camera", "Then": "11" },
		{ "Id": 11, "Type": "SpawnActor", "Values": { "Class": "TestActor", "Location": [5, 0, 0] }, "Then": "12" },
		{ "Id": 12, "Type": "SetVariable", "Variable": "Made", "Inputs": { "Value": "11.Actor" }, "Then": "13" },
		{ "Id": 13, "Type": "SetVariable", "Variable": "Kind", "Inputs": { "Value": "14" } },
		{ "Id": 14, "Type": "GetComponentValue", "Component": "RigidBody", "Property": "Type" },
		{ "Id": 20, "Type": "CustomEvent", "Name": "Clear", "Then": "21" },
		{ "Id": 21, "Type": "Call", "Class": "Actor", "Function": "Destroy", "Inputs": { "Target": "22" } },
		{ "Id": 22, "Type": "GetVariable", "Variable": "Made" }])");
	const FEntity Lamp = Fixture.AddActor("Lamp", "Lamp");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.AddComponent<FPointLightComponent>(Lamp).Intensity = 2.0f;
	Registry.AddComponent<FCameraComponent>(Lamp);
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Get<float>(Lamp, "Before") == 2.0f);
	CHECK(Registry.GetComponent<FPointLightComponent>(Lamp).Intensity == 7.0f);
	CHECK(Registry.GetComponent<FPointLightComponent>(Lamp).Color == glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK_FALSE(Fixture.Get<bool>(Lamp, "Had"));
	REQUIRE(Registry.HasComponent<FRigidBodyComponent>(Lamp));
	CHECK(Registry.GetComponent<FRigidBodyComponent>(Lamp).Type == EBodyType::Kinematic);
	CHECK(Fixture.Get<std::string>(Lamp, "Kind") == "Kinematic");
	CHECK_FALSE(Registry.HasComponent<FCameraComponent>(Lamp));
	const FEntity Made = Fixture.Get<FEntity>(Lamp, "Made");
	REQUIRE(Fixture.Get(Made) != nullptr);
	CheckNear(Fixture.Get(Made)->GetActorLocation(), FVector(5.0f, 0.0f, 0.0f));
	FScopedLogCapture Log;
	IBlueprintInstance& Blueprint = *Fixture.World->GetActor(Lamp)->GetBlueprint();
	CHECK(Blueprint.CallEvent("Clear", {}));
	CHECK_FALSE(Registry.IsValid(Made));
	Fixture.Tick();
	// Again, when it is gone: that is said, and the game goes on.
	CHECK(Blueprint.CallEvent("Clear", {}));
	CHECK(Blueprint.CallEvent("Clear", {}));
	CHECK(Log.Count("Blueprint Lamp") == 1);
	CHECK(Log.Count("it is given no actor, or one that is gone") == 1);
}

TEST_CASE("Buttons tell the Blueprints of all that is above them")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph("Menu",
					 LogVariable,
					 R"([
		{ "Id": 1, "Type": "ButtonEvent", "Then": "101" }, )" +
						 MakeNoteOf(101, "1.Button") + R"(,
		{ "Id": 2, "Type": "ButtonEvent", "Button": "Quit", "Event": "Pressed", "Then": "111" }, )" +
						 MakeNote(111, "down") + "]");
	const FEntity Menu = Fixture.AddActor("Menu", "Menu");
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Menu).Size = glm::vec2(200.0f);
	const FEntity Quit = Fixture.Scene.CreateEntity("Quit");
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Quit).Size = glm::vec2(200.0f);
	Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Quit);
	REQUIRE(Fixture.Scene.SetParent(Quit, Menu));
	FWidgetInput Mouse;
	Fixture.Desc.WidgetInput = &Mouse;
	Fixture.Start();
	Fixture.Tick();
	FWidgetPointer Pointer;
	Pointer.ScreenSize = glm::vec2(1080.0f);
	Pointer.Position = glm::vec2(50.0f);
	const auto Frame = [&](bool bDown)
	{
		Pointer.bPressed = bDown && !Pointer.bDown;
		Pointer.bReleased = !bDown && Pointer.bDown;
		Pointer.bDown = bDown;
		Mouse.Update(Fixture.Scene, Pointer);
		Fixture.Tick();
	};
	Frame(false);
	Frame(true);
	Frame(false);
	CHECK(Fixture.Get<std::string>(Menu, "Log") == "down Quit ");
}

TEST_CASE("A game instance that is a Blueprint lasts from level to level, and everything finds it")
{
	FBlueprintFixture Fixture;
	Fixture.Add("Session",
				R"({ "Parent": "GameInstance", "Variables": [{ "Name": "Score", "Type": "Int" },
			{ "Name": "Log", "Type": "String" }], "Nodes": [
		{ "Id": 1, "Type": "BeginPlay", "Then": "101" }, )" +
					MakeNote(101, "init") + "] }");
	Fixture.AddGraph("Coin", "[]", R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Class": "Session", "Variable": "Score", "Inputs": { "Value": "3" } },
		{ "Id": 3, "Type": "AddInt", "Inputs": { "A": "4" }, "Values": { "B": 5 } },
		{ "Id": 4, "Type": "GetVariable", "Class": "Session", "Variable": "Score" }])");
	const std::unique_ptr<UObject> Session = Fixture.Classes.Find("Session")->CreateObject();
	Fixture.Desc.GameInstance = static_cast<UGameInstance*>(Session.get());
	bool bChangingLevel = true;
	Fixture.Desc.IsChangingLevel = [&bChangingLevel]() { return bChangingLevel; };
	Fixture.AddActor("Coin", "Coin");
	for (int32 Level = 0; Level < 2; ++Level)
	{
		Fixture.Start();
		Fixture.Tick();
		Fixture.World.reset();
	}
	const UClass& Class = *Session->GetClass();
	CHECK(std::get<int32>(Class.FindProperty("Score")->Get(*Session)) == 10);
	CHECK(std::get<std::string>(Class.FindProperty("Log")->Get(*Session)) == "init ");
	Fixture.Desc.GameInstance = nullptr;
}

TEST_CASE("Blueprints save their variables, and load those that they have")
{
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_blueprint_saves";
	std::filesystem::remove_all(Folder);
	const FSaveGameStore Store(Folder);
	FBlueprintFixture Fixture;
	Fixture.Desc.SaveGames = &Store;
	Fixture.AddGraph("Hero",
					 R"([{ "Name": "Coins", "Type": "Int" }, { "Name": "Keys", "Type": "String[]" },
			{ "Name": "Friend", "Type": "Actor" }, { "Name": "Found", "Type": "Bool" }])",
					 R"([
		{ "Id": 1, "Type": "CustomEvent", "Name": "Save", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Coins", "Values": { "Value": 30 }, "Then": "3" },
		{ "Id": 3, "Type": "ListAdd", "Variable": "Keys", "Values": { "Item": "Gold" }, "Then": "4" },
		{ "Id": 4, "Type": "SaveVariables", "Values": { "Slot": "One" } },
		{ "Id": 5, "Type": "CustomEvent", "Name": "Load", "Then": "6" },
		{ "Id": 6, "Type": "LoadVariables", "Values": { "Slot": "One" }, "Then": "7" },
		{ "Id": 7, "Type": "SetVariable", "Variable": "Found", "Inputs": { "Value": "6.Loaded" } }])");
	const FEntity First = Fixture.AddActor("First", "Hero");
	const FEntity Second = Fixture.AddActor("Second", "Hero");
	Fixture.Start();
	Fixture.Tick();
	IBlueprintInstance& Blueprint = *Fixture.World->GetActor(Second)->GetBlueprint();
	CHECK(Blueprint.CallEvent("Load", {}));
	CHECK_FALSE(Fixture.Get<bool>(Second, "Found"));
	CHECK(Fixture.World->GetActor(First)->GetBlueprint()->CallEvent("Save", {}));
	CHECK(Blueprint.CallEvent("Load", {}));
	CHECK(Fixture.Get<bool>(Second, "Found"));
	CHECK(Fixture.Get<int32>(Second, "Coins") == 30);
	const AActor* const Actor = Fixture.World->GetActor(Second);
	const std::vector<FDynamicValue> Keys = Actor->GetClass()->FindProperty("Keys")->GetList(*Actor);
	REQUIRE(Keys.size() == 1);
	CHECK(std::get<std::string>(Keys.front()) == "Gold");
	Fixture.World.reset();
	std::filesystem::remove_all(Folder);
}
