#include "../LogCapture.h"
#include "Core/LandscapeLibrary.h"
#include "Core/WidgetInput.h"
#include "WorldFixture.h"

#include <algorithm>
#include <string>

namespace
{
using FEvents = std::vector<std::string>;
} // namespace

TEST_CASE("The world runs an entity's actor and components from BeginPlay to EndPlay")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Door", {{"TestActor", {}}, {"RecorderComponent", {}}});
	Fixture.Start();
	CHECK(TakeGameplayEvents().empty());

	URecorderComponent::bRecordTicks = true;
	Fixture.Tick(0.25);
	// Components begin before their actor, which made the first of them itself, and tick after it.
	CHECK(TakeGameplayEvents() == FEvents{"Door Recorder.BeginPlay 5",
										  "Door RecorderComponent.BeginPlay 5",
										  "Door BeginPlay",
										  "Door Tick",
										  "Door Recorder.Tick",
										  "Door RecorderComponent.Tick"});
	ATestActor* Actor = Fixture.Get(Entity);
	REQUIRE(Actor != nullptr);
	CHECK(Actor->LastTick == 0.25f);
	CHECK(Actor->GetEntity() == Entity);
	CHECK(Actor->GetWorld() == Fixture.World.get());
	CHECK(Actor->Recorder->GetOwner() == Actor);
	CHECK(Actor->Recorder->GetWorld() == Fixture.World.get());
	CHECK(Actor->FindComponentByClass<URecorderComponent>() == Actor->Recorder);
	CHECK(Actor->FindComponentByClass<UActorComponent>() == Actor->Recorder);

	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(Actor->NumFixedTicks == 1);
	Fixture.Tick(0.5);
	CHECK(Actor->NumTicks == 2);
	CHECK(Fixture.World->GetTimeSeconds() == doctest::Approx(0.75f));
	CHECK(Fixture.World->GetDeltaSeconds() == 0.5f);

	TakeGameplayEvents();
	Fixture.World.reset();
	CHECK(TakeGameplayEvents() ==
		  FEvents{"Door EndPlay Quit", "Door Recorder.EndPlay Quit", "Door RecorderComponent.EndPlay Quit"});
	CHECK(Fixture.Scene.GetRegistry().IsValid(Entity));
}

TEST_CASE("Objects get their saved values before any begins to play")
{
	FWorldFixture Fixture;
	const FEntity First = Fixture.AddEntity(
		"First", {{"TestActor", {{"Title", std::string("Gate")}}}, {"RecorderComponent", {{"Amount", int32(12)}}}});
	const FEntity Marker = Fixture.Scene.CreateEntity("Marker");
	const FEntity Second = Fixture.AddEntity("Second", {{"DerivedActor", {}}});
	Fixture.GetEntries(Second)[0].Fields = {{"Open", false},
											{"Count", int32(4)},
											{"Mask", uint32(9)},
											{"Speed", 2.5f},
											{"Size", FVector2D(3.0f, 4.0f)},
											{"Offset", FVector(5.0f, 6.0f, 7.0f)},
											{"Color", FVector4(1.0f, 0.0f, 0.0f, 0.5f)},
											{"Turn", FQuat(0.0f, 1.0f, 0.0f, 0.0f)},
											{"Angles", FVector(1.0f, 2.0f, 3.0f)},
											{"Title", std::string("Hall")},
											{"Marker", Marker},
											{"Sound", FAssetRef{EAssetType::Sound, 8}},
											{"Target", First},
											{"Spawned", std::string("DerivedActor")},
											{"Secret", 0.25f},
											{"Extra", 6.0f}};
	// First begins to play before Second, and sees its values all the same.
	std::string SeenTitle;
	ATestActor::OnBeginPlay = [&Fixture, &SeenTitle, Second](ATestActor& Actor)
	{
		if (Actor.GetName() == "First")
		{
			SeenTitle = Fixture.Get(Second)->Title;
		}
	};
	Fixture.Start();
	Fixture.Tick();
	CHECK(SeenTitle == "Hall");
	CHECK(Fixture.Get(First)->Title == "Gate");
	CHECK(Fixture.Get(First)->Speed == 1.5f);

	const ADerivedActor* Actor = Cast<ADerivedActor>(Fixture.World->GetActor(Second));
	REQUIRE(Actor != nullptr);
	CHECK_FALSE(Actor->bOpen);
	CHECK(Actor->Count == 4);
	CHECK(Actor->Mask == 9);
	CHECK(Actor->Speed == 2.5f);
	CHECK(Actor->Size == FVector2D(3.0f, 4.0f));
	CHECK(Actor->Offset == FVector(5.0f, 6.0f, 7.0f));
	CHECK(Actor->Color == FVector4(1.0f, 0.0f, 0.0f, 0.5f));
	CHECK(Actor->Turn == FQuat(0.0f, 1.0f, 0.0f, 0.0f));
	CHECK(Actor->Angles == FRotator(1.0f, 2.0f, 3.0f));
	CHECK(Actor->Title == "Hall");
	CHECK(Actor->Marker == Marker);
	CHECK(Actor->Sound.Id == 8);
	CHECK(Actor->Target == Fixture.Get(First));
	CHECK(Actor->Spawned.Get() == ADerivedActor::StaticClass());
	CHECK(Actor->GetSecret() == 0.25f);
	CHECK(Actor->Extra == 6.0f);

	const FEvents Events = TakeGameplayEvents();
	CHECK(std::find(Events.begin(), Events.end(), "First RecorderComponent.BeginPlay 12") != Events.end());

	// What tools see of them: the visible properties, with what they hold now.
	const std::vector<FScriptEntry> Live = Fixture.World->GetLiveClasses(Second);
	REQUIRE(Live.size() == 2);
	CHECK(Live[0].ClassName == "DerivedActor");
	CHECK(Live[1].ClassName == "RecorderComponent");
	const bool bHasTicks = std::any_of(Live[0].Fields.begin(),
									   Live[0].Fields.end(),
									   [](const FScriptField& Field)
									   { return Field.Name == "NumTicks" && Field.Value == FDynamicValue(int32(1)); });
	CHECK(bHasTicks);
	CHECK(Fixture.World->GetLiveClasses(Marker).empty());
}

TEST_CASE("Values and classes that do not fit are said once and left out")
{
	FWorldFixture Fixture;
	FScopedLogCapture Log;
	const FEntity Entity = Fixture.AddEntity("Odd",
											 {{"TestActor",
											   {{"Speed", std::string("fast")},
												{"Nothing", 1.0f},
												{"NumTicks", int32(50)},
												{"Sound", FAssetRef{EAssetType::Mesh, 2}},
												{"Spawned", std::string("Actor")},
												{"Count", int32(8)}}},
											  {"Missing", {}},
											  {"AbstractActor", {}},
											  {"", {}},
											  {"DerivedActor", {}}});
	Fixture.Start();
	Fixture.Tick();
	Fixture.Tick();
	const ATestActor* Actor = Fixture.Get(Entity);
	REQUIRE(Actor != nullptr);
	CHECK(Actor->GetClass() == ATestActor::StaticClass());
	CHECK(Actor->Speed == 1.5f);
	CHECK(Actor->NumTicks == 2);
	CHECK(Actor->Count == 8);
	CHECK(Log.Count("TestActor's Speed is not used: the property cannot hold it") == 1);
	CHECK(Log.Count("TestActor's Nothing is not used: the class has no editable property") == 1);
	CHECK(Log.Count("TestActor's NumTicks is not used: the class has no editable property") == 1);
	CHECK(Log.Count("TestActor's Sound is not used") == 1);
	CHECK(Log.Count("TestActor's Spawned is not used") == 1);
	CHECK(Log.Count("no C++ class called Missing") == 1);
	CHECK(Log.Count("AbstractActor is abstract") == 1);
	CHECK(Log.Count("one that is a TestActor cannot be a DerivedActor too") == 1);
	CHECK(Log.Messages.size() == 8);
}

TEST_CASE("The world follows entities that appear, go and change while it plays")
{
	FWorldFixture Fixture;
	Fixture.Start();
	Fixture.Tick();

	const FEntity Entity = Fixture.AddEntity("Late", {{"RecorderComponent", {}}});
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Late RecorderComponent.BeginPlay 5"});
	// An entity with components only is a plain actor.
	AActor* Plain = Fixture.World->GetActor(Entity);
	REQUIRE(Plain != nullptr);
	CHECK(Plain->GetClass() == AActor::StaticClass());

	// A second component of the class starts; the first goes on.
	UActorComponent* First = Plain->FindComponentByClass<URecorderComponent>();
	Fixture.GetEntries(Entity).push_back({"RecorderComponent", {{"Amount", int32(6)}}});
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Late RecorderComponent.BeginPlay 6"});
	CHECK(Plain->FindComponentByClass<URecorderComponent>() == First);
	Fixture.GetEntries(Entity).pop_back();
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Late RecorderComponent.EndPlay RemovedFromWorld"});

	// Another class of actor is another object.
	Fixture.GetEntries(Entity) = {{"TestActor", {}}};
	Fixture.Tick();
	CHECK(TakeGameplayEvents() ==
		  FEvents{"Late RecorderComponent.EndPlay RemovedFromWorld", "Late Recorder.BeginPlay 5", "Late BeginPlay"});
	CHECK(Fixture.Get(Entity) != nullptr);
	Fixture.Scene.GetRegistry().RemoveComponent<FActorClassComponent>(Entity);
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Late EndPlay RemovedFromWorld", "Late Recorder.EndPlay RemovedFromWorld"});
	CHECK(Fixture.Get(Entity) == nullptr);

	// Entities destroyed by others end at the next update; their name is gone by then.
	const FEntity Gone = Fixture.AddEntity("Gone", {{"TestActor", {}}});
	Fixture.Tick();
	TakeGameplayEvents();
	Fixture.Scene.DestroyEntity(Gone);
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{" EndPlay Destroyed", " Recorder.EndPlay Destroyed"});
	CHECK(Fixture.World->GetActor(Gone) == nullptr);
}

TEST_CASE("Actors spawn others, which have begun to play when SpawnActor returns")
{
	FWorldFixture Fixture;
	Fixture.AddEntity("Spawner", {{"TestActor", {{"Spawned", std::string("DerivedActor")}}}});
	ATestActor* Child = nullptr;
	ATestActor::OnBeginPlay = [&Child](ATestActor& Actor)
	{
		if (Actor.GetName() == "Spawner")
		{
			Child = Actor.GetWorld()->SpawnActor(Actor.Spawned, FVector(1.0f, 2.0f, 3.0f), FRotator(0.0f, 90.0f, 0.0f));
			REQUIRE(Child != nullptr);
			CHECK(Child->GetName() == "DerivedActor");
			CHECK(Child->GetClass() == ADerivedActor::StaticClass());
			CHECK(TakeGameplayEvents().back() == "DerivedActor BeginPlay");
		}
	};
	Fixture.Start();
	Fixture.Tick();
	REQUIRE(Child != nullptr);
	CheckNear(Child->GetActorLocation(), FVector(1.0f, 2.0f, 3.0f));
	CheckNear(Child->GetActorForwardVector(), FVector(-1.0f, 0.0f, 0.0f));
	// It was there when the actors began to tick, so it ticked in the same frame.
	CHECK(Child->NumTicks == 1);

	// What is spawned during ticks ticks from the next frame on.
	ATestActor* Later = nullptr;
	Child->OnTick = [&Later](ATestActor& Actor)
	{
		if (Later == nullptr)
		{
			Later = Actor.GetWorld()->SpawnActor<ATestActor>();
		}
	};
	Fixture.Tick();
	REQUIRE(Later != nullptr);
	CHECK(Later->NumTicks == 0);
	Fixture.Tick();
	CHECK(Later->NumTicks == 1);

	CHECK(Fixture.World->GetAllActorsOfClass<ATestActor>().size() == 3);
	CHECK(Fixture.World->GetAllActorsOfClass<ADerivedActor>() ==
		  std::vector<ADerivedActor*>{static_cast<ADerivedActor*>(Child)});
	CHECK(Fixture.World->FindActor("Spawner") != nullptr);
	CHECK(Fixture.World->FindActor("Nobody") == nullptr);
}

TEST_CASE("What cannot be spawned is said")
{
	FWorldFixture Fixture;
	Fixture.Start();
	FScopedLogCapture Log;
	CHECK(Fixture.World->SpawnActor(static_cast<const UClass*>(nullptr)) == nullptr);
	CHECK(Fixture.World->SpawnActor(URecorderComponent::StaticClass()) == nullptr);
	CHECK(Fixture.World->SpawnActor(AAbstractActor::StaticClass()) == nullptr);
	CHECK(Fixture.World->SpawnPrefab("Prefabs/Any.prefab.json", FVector(0.0f)) == nullptr);
	CHECK(Log.Count("no class was given") == 1);
	CHECK(Log.Count("its class is not an actor") == 1);
	CHECK(Log.Count("its class is abstract") == 1);
	CHECK(Log.Count("the world has no prefabs") == 1);
	CHECK(Fixture.World->GetAllActorsOfClass<AActor>().empty());
}

TEST_CASE("Prefabs spawn with the actors in them")
{
	FWorldFixture Fixture;
	Fixture.Desc.Instantiate = [&Fixture](std::string_view Path)
	{
		std::vector<FEntity> Entities;
		if (Path == "Enemy")
		{
			Entities.push_back(Fixture.AddEntity("Enemy", {{"TestActor", {}}}));
			Entities.push_back(Fixture.AddEntity("Weapon", {{"RecorderComponent", {}}}));
			Entities.push_back(Fixture.Scene.CreateEntity("Hat"));
			Fixture.Scene.SetParent(Entities[1], Entities[0]);
			Fixture.Scene.SetParent(Entities[2], Entities[0]);
		}
		return Entities;
	};
	Fixture.Start();
	AActor* Enemy = Fixture.World->SpawnPrefab("Enemy", FVector(4.0f, 0.0f, 0.0f));
	REQUIRE(Enemy != nullptr);
	CHECK(Cast<ATestActor>(Enemy) != nullptr);
	CHECK(Enemy->GetActorLocation() == FVector(4.0f, 0.0f, 0.0f));
	CHECK(TakeGameplayEvents() ==
		  FEvents{"Enemy Recorder.BeginPlay 5", "Enemy BeginPlay", "Weapon RecorderComponent.BeginPlay 5"});
	CHECK(Fixture.World->FindActor("Hat")->GetAttachParentActor() == Enemy);
	CHECK(Fixture.World->SpawnPrefab("Nothing", FVector(0.0f)) == nullptr);
}

TEST_CASE("Destroying an actor ends its children, and clears the properties that point to it")
{
	FWorldFixture Fixture;
	const FEntity Parent = Fixture.AddEntity("Parent", {{"TestActor", {}}});
	const FEntity Child = Fixture.AddEntity("Child", {{"TestActor", {}}});
	Fixture.AddEntity("Watcher", {{"TestActor", {{"Target", Child}}}});
	Fixture.Scene.SetParent(Child, Parent);
	Fixture.Start();
	Fixture.Tick();
	ATestActor* Watcher = Cast<ATestActor>(Fixture.World->FindActor("Watcher"));
	ATestActor* ChildActor = Fixture.Get(Child);
	REQUIRE(Watcher->Target == ChildActor);
	Watcher->Friends = {ChildActor, Watcher, nullptr, Fixture.Get(Parent)};
	Watcher->Parts = {ChildActor->Recorder, Watcher->Recorder};
	TakeGameplayEvents();

	Fixture.Get(Parent)->OnTick = [ChildActor, Watcher](ATestActor& Actor)
	{
		Actor.Destroy();
		CHECK(Actor.IsPendingKill());
		CHECK(ChildActor->IsPendingKill());
		CHECK_FALSE(IsValid(Watcher->Target));
		// The object is still there, but is nowhere and changes nothing.
		CHECK(Actor.GetActorLocation() == FVector(0.0f));
		Actor.SetActorLocation(FVector(1.0f));
		Actor.SetName("Ghost");
		CHECK(Actor.GetName().empty());
		CHECK_FALSE(Actor.AttachToActor(Watcher));
		CHECK_FALSE(Watcher->AttachToActor(&Actor));
		CHECK_FALSE(static_cast<bool>(Actor.FindComponent<FTransformComponent>()));
		// Once more does nothing.
		Actor.Destroy();
	};
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Parent EndPlay Destroyed",
										  "Parent Recorder.EndPlay Destroyed",
										  "Child EndPlay Destroyed",
										  "Child Recorder.EndPlay Destroyed"});
	CHECK(Watcher->Target == nullptr);
	// Lists keep their length.
	CHECK(Watcher->Friends == TArray<AActor*>{nullptr, Watcher, nullptr, nullptr});
	CHECK(Watcher->Parts == TArray<TObjectPtr<UActorComponent>>{nullptr, Watcher->Recorder});
	CHECK_FALSE(Fixture.Scene.GetRegistry().IsValid(Parent));
	CHECK_FALSE(Fixture.Scene.GetRegistry().IsValid(Child));
	CHECK(Fixture.World->GetAllActorsOfClass<ATestActor>() == std::vector<ATestActor*>{Watcher});
}

TEST_CASE("An actor can destroy itself as it begins to play")
{
	FWorldFixture Fixture;
	Fixture.AddEntity("Brief", {{"TestActor", {}}});
	ATestActor::OnBeginPlay = [](ATestActor& Actor) { Actor.Destroy(); };
	Fixture.Start();
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Brief Recorder.BeginPlay 5",
										  "Brief BeginPlay",
										  "Brief EndPlay Destroyed",
										  "Brief Recorder.EndPlay Destroyed"});
	CHECK(Fixture.World->FindActor("Brief") == nullptr);
}

TEST_CASE("Nothing is spawned while the world ends")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Last", {{"TestActor", {}}});
	const FEntity Plain = Fixture.Scene.CreateEntity("Plain");
	Fixture.Start();
	Fixture.Tick();

	FScopedLogCapture Log;
	ATestActor* Actor = Fixture.Get(Entity);
	AActor* Spawned = Actor;
	AActor* Found = Actor;
	Actor->OnEndPlay = [Plain, &Spawned, &Found](ATestActor& Ending)
	{
		Spawned = Ending.GetWorld()->SpawnActor<ATestActor>();
		Found = Ending.GetWorld()->GetActor(Plain);
	};
	Fixture.World.reset();
	CHECK(Spawned == nullptr);
	CHECK(Found == nullptr);
	CHECK(Log.Count("the game is ending") == 1);
}

TEST_CASE("Ticks can come less often, or not at all")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Slow", {{"TestActor", {}}});
	Fixture.Start();
	ATestActor* Actor = Fixture.Get(Entity);
	Actor->PrimaryActorTick.TickInterval = 0.25f;
	Fixture.Tick(0.1);
	Fixture.Tick(0.1);
	CHECK(Actor->NumTicks == 0);
	Fixture.Tick(0.1);
	CHECK(Actor->NumTicks == 1);
	CHECK(Actor->LastTick == doctest::Approx(0.3f));
	Actor->PrimaryActorTick.bCanEverTick = false;
	Fixture.Tick(1.0);
	CHECK(Actor->NumTicks == 1);
}

TEST_CASE("Components can be added while the game plays")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.Scene.CreateEntity("Crate");
	Fixture.Start();
	AActor* Actor = Fixture.World->GetActor(Entity);
	URecorderComponent* Added = Actor->AddComponentByClass<URecorderComponent>();
	REQUIRE(Added != nullptr);
	CHECK(TakeGameplayEvents() == FEvents{"Crate RecorderComponent.BeginPlay 5"});
	// It is the code's, so the entity's list of classes, which has none, does not end it.
	Fixture.Tick();
	CHECK(Actor->FindComponentByClass<URecorderComponent>() == Added);

	FScopedLogCapture Log;
	CHECK(Actor->AddComponentByClass(UActorComponent::StaticClass()) == nullptr);
	CHECK(Actor->AddComponentByClass(ATestActor::StaticClass()) == nullptr);
	CHECK(Actor->AddComponentByClass(nullptr) == nullptr);
	CHECK(Log.Messages.size() == 3);
}

TEST_CASE("Actors and their components hear whom they touch")
{
	FWorldFixture Fixture;
	const FEntity Ball = Fixture.AddEntity("Ball", {{"TestActor", {}}});
	const FEntity Wall = Fixture.Scene.CreateEntity("Wall");
	const FEntity Zone = Fixture.AddEntity("Zone", {{"RecorderComponent", {}}});
	const FEntity Rock = Fixture.Scene.CreateEntity("Rock");
	// From before the world was there.
	Fixture.Physics.Step({{ECollisionEventType::Begin, Ball, Rock, false}});
	Fixture.Start();
	Fixture.World->FixedUpdate(1.0 / 60.0);
	TakeGameplayEvents();

	Fixture.Physics.Step({{ECollisionEventType::Begin, Wall, Ball, false},
						  {ECollisionEventType::Begin, Ball, Zone, true},
						  {ECollisionEventType::Begin, Wall, Rock, false}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents() == FEvents{"Ball Hit Wall",
										  "Ball Recorder.Hit Wall",
										  "Ball BeginOverlap Zone",
										  "Ball Recorder.BeginOverlap Zone",
										  "Zone RecorderComponent.BeginOverlap Ball"});
	// Each step's events are told once.
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents().empty());

	Fixture.Physics.Step({{ECollisionEventType::End, Ball, Wall, false}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents() == FEvents{"Ball EndHit Wall"});

	// When one that is touched goes, the other is told at once, and not again when physics notices.
	Fixture.World->GetActor(Zone)->Destroy();
	CHECK(TakeGameplayEvents() ==
		  FEvents{"Ball EndOverlap a destroyed actor", "Zone RecorderComponent.EndPlay Destroyed"});
	Fixture.Physics.Step({{ECollisionEventType::End, Ball, Zone, true}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents().empty());
}

TEST_CASE("Actors hear where they were hit and how hard, each from its own side")
{
	FWorldFixture Fixture;
	const FEntity Ball = Fixture.AddEntity("Ball", {{"TestActor", {}}});
	const FEntity Table = Fixture.AddEntity("Table", {{"TestActor", {}}});
	const FEntity Leg = Fixture.Scene.CreateEntity("Leg");
	Fixture.Start();
	FCollisionEvent Event{ECollisionEventType::Begin, Table, Ball, false};
	Event.ColliderA = Leg;
	Event.ColliderB = Ball;
	Event.Position = glm::vec3(1.0f, 2.0f, 3.0f);
	Event.Normal = glm::vec3(1.0f, 0.0f, 0.0f);
	Event.Speed = 5.0f;
	Event.Impulse = 10.0f;
	Fixture.Physics.Step({Event});
	Fixture.World->FixedUpdate(1.0 / 60.0);

	AActor* const BallActor = Fixture.World->GetActor(Ball);
	AActor* const TableActor = Fixture.World->GetActor(Table);
	AActor* const LegActor = Fixture.World->GetActor(Leg);
	const FImpact OnTable = static_cast<ATestActor*>(TableActor)->LastImpact;
	CHECK(OnTable.Other == BallActor);
	CHECK(OnTable.Location == FVector(1.0f, 2.0f, 3.0f));
	CHECK(OnTable.Normal == FVector(1.0f, 0.0f, 0.0f));
	CHECK(OnTable.Speed == 5.0f);
	CHECK(OnTable.Impulse == 10.0f);
	CHECK(OnTable.Collider == LegActor);
	CHECK(OnTable.OtherCollider == BallActor);
	const FImpact OnBall = static_cast<ATestActor*>(BallActor)->LastImpact;
	CHECK(OnBall.Other == TableActor);
	CHECK(OnBall.Location == FVector(1.0f, 2.0f, 3.0f));
	CHECK(OnBall.Normal == FVector(-1.0f, 0.0f, 0.0f));
	CHECK(OnBall.Impulse == 10.0f);
	CHECK(OnBall.Collider == BallActor);
	CHECK(OnBall.OtherCollider == LegActor);
}

TEST_CASE("Actors hear once that a joint of theirs broke, and may end at it")
{
	FWorldFixture Fixture;
	const FEntity Lamp = Fixture.AddEntity("Lamp", {{"TestActor", {}}});
	const FEntity Ceiling = Fixture.AddEntity("Ceiling", {{"RecorderComponent", {}}});
	const FEntity Hook = Fixture.Scene.CreateEntity("Hook");
	const FEntity Rope = Fixture.AddEntity("Rope", {{"TestActor", {}}});
	Fixture.Start();
	Fixture.World->FixedUpdate(1.0 / 60.0);
	TakeGameplayEvents();
	Fixture.Physics.Step({}, {{Lamp, Lamp, Ceiling, 100.0f}, {Hook, Hook, NullEntity, 1.0f}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents() == FEvents{"Lamp JointBroken Lamp",
										  "Lamp Recorder.JointBroken Lamp",
										  "Ceiling RecorderComponent.JointBroken Lamp"});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents().empty());

	// A joint on an entity below the body, which is told too. Nobody is told of a joint that is gone.
	ATestActor* const RopeActor = static_cast<ATestActor*>(Fixture.World->GetActor(Rope));
	RopeActor->OnJointBroken = [](ATestActor& Actor) { Actor.Destroy(); };
	Fixture.Physics.Step({}, {{Rope, Lamp, Ceiling, 100.0f}});
	Fixture.World->FixedUpdate(1.0 / 60.0);
	CHECK(TakeGameplayEvents() ==
		  FEvents{"Rope JointBroken Rope", "Rope EndPlay Destroyed", "Rope Recorder.EndPlay Destroyed"});
}

TEST_CASE("The actors of a model and those above it hear of its animations' events")
{
	FWorldFixture Fixture;
	const FEntity Hero = Fixture.AddEntity("Hero", {{"TestActor", {}}});
	const FEntity Model = Fixture.AddEntity("Model", {{"RecorderComponent", {}}});
	const FEntity Arms = Fixture.Scene.CreateEntity("Arms");
	REQUIRE(Fixture.Scene.SetParent(Model, Hero));
	REQUIRE(Fixture.Scene.SetParent(Arms, Model));
	Fixture.AddEntity("Bystander", {{"TestActor", {}}});
	Fixture.Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Model).Events = {"Left", "Right"};
	Fixture.Scene.GetRegistry().AddComponent<FAnimationLayerComponent>(Arms).Events = {"Loaded"};
	Fixture.Start();
	Fixture.World->FixedUpdate(1.0 / 60.0);
	TakeGameplayEvents();
	Fixture.Tick();
	CHECK(TakeGameplayEvents() == FEvents{"Model RecorderComponent.Left Model",
										  "Hero Left Model",
										  "Hero Recorder.Left Model",
										  "Model RecorderComponent.Right Model",
										  "Hero Right Model",
										  "Hero Recorder.Right Model",
										  "Model RecorderComponent.Loaded Arms",
										  "Hero Loaded Arms",
										  "Hero Recorder.Loaded Arms"});

	// An actor that ends at one hears of no more, and neither does what goes with it.
	Fixture.Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Model).Events = {"End", "Left"};
	Fixture.Scene.GetRegistry().GetComponent<FAnimationLayerComponent>(Arms).Events.clear();
	Fixture.Tick();
	const FEvents Ended = TakeGameplayEvents();
	REQUIRE(Ended.size() >= 2);
	CHECK(Ended[0] == "Model RecorderComponent.End Model");
	CHECK(Ended[1] == "Hero End Model");
	CHECK(std::count(Ended.begin(), Ended.end(), "Hero Left Model") == 0);
}

TEST_CASE("Traces, overlaps and pushes go to the physics world")
{
	FWorldFixture Fixture;
	const FEntity Wall = Fixture.Scene.CreateEntity("Wall");
	Fixture.Start();
	AActor* Actor = Fixture.World->GetActor(Wall);
	FHitResult Hit;
	CHECK_FALSE(Fixture.World->LineTraceSingle(Hit, FVector(0.0f), FVector(0.0f, 0.0f, -10.0f)));
	CHECK(Hit.GetActor() == nullptr);

	const FEntity Door = Fixture.Scene.CreateEntity("Door");
	Fixture.Physics.Hit = {Wall, FVector(0.0f, 0.0f, -4.0f), FVector(0.0f, 0.0f, 1.0f), 4.0f, Door};
	CHECK(Fixture.World->LineTraceSingle(Hit, FVector(0.0f), FVector(0.0f, 0.0f, -10.0f), Actor, 2));
	CHECK(Hit.GetActor() == Actor);
	CHECK(Hit.Collider == Fixture.World->GetActor(Door));
	CHECK(Hit.Location == FVector(0.0f, 0.0f, -4.0f));
	CHECK(Hit.Normal == FVector(0.0f, 0.0f, 1.0f));
	CHECK(Hit.Distance == 4.0f);
	CheckNear(Fixture.Physics.RayEnd, FVector(0.0f, 0.0f, -10.0f));
	CHECK(Fixture.Physics.RayIgnored == Wall);
	CHECK(Fixture.Physics.RayLayers == 2);
	// A trace to where it starts has no direction.
	CHECK_FALSE(Fixture.World->LineTraceSingle(Hit, FVector(1.0f), FVector(1.0f)));

	Fixture.Physics.Overlapping = {Wall};
	CHECK(Fixture.World->SphereOverlapActors(FVector(0.0f), 1.0f) == std::vector<AActor*>{Actor});
	CHECK(Actor->AddImpulse(FVector(1.0f, 0.0f, 0.0f)));
	CHECK(Fixture.Physics.Pushed == Wall);
	CHECK(Actor->AddForce(FVector(2.0f, 0.0f, 0.0f)));
	CHECK(Fixture.Physics.Push == FVector(2.0f, 0.0f, 0.0f));
}

TEST_CASE("The world knows how high the ground of a landscape is")
{
	FWorldFixture Fixture;
	FLandscapeLibrary Landscapes;
	const FEntity Ground = Fixture.Scene.CreateEntity("Ground");
	Fixture.Scene.GetRegistry().AddComponent<FLandscapeComponent>(Ground).LandscapeId =
		Landscapes.Add(FLandscape::MakeFlat({1, 1, 1.0f}));
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Ground).Position = FVector(0.0f, 3.0f, 0.0f);
	Fixture.Start();
	CHECK_FALSE(Fixture.World->GetLandscapeHeight(FVector(0.0f)).has_value());
	Fixture.Desc.Landscapes = &Landscapes;
	Fixture.Start();
	CHECK(Fixture.World->GetLandscapeHeight(FVector(10.0f, 50.0f, -10.0f)) == std::optional<float>(3.0f));
	CHECK_FALSE(Fixture.World->GetLandscapeHeight(FVector(40.0f, 0.0f, 0.0f)).has_value());
}

TEST_CASE("A world without physics, sound, assets or input still runs")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Alone", {{"TestActor", {}}});
	Fixture.Desc.Physics = nullptr;
	Fixture.Desc.Input = nullptr;
	Fixture.Start();
	Fixture.World->FixedUpdate(1.0 / 60.0);
	Fixture.Tick();
	AActor* Actor = Fixture.World->GetActor(Entity);
	FHitResult Hit;
	CHECK_FALSE(Fixture.World->LineTraceSingle(Hit, FVector(0.0f), FVector(1.0f)));
	CHECK(Fixture.World->SphereOverlapActors(FVector(0.0f), 1.0f).empty());
	CHECK_FALSE(Actor->AddForce(FVector(1.0f)));
	CHECK_FALSE(Actor->AddImpulse(FVector(1.0f)));
	CHECK_FALSE(Fixture.World->PlaySound2D(FSoundAsset{1}));
	CHECK_FALSE(Fixture.World->PlaySoundAtLocation(FSoundAsset{1}, FVector(0.0f)));
	Fixture.World->SetSoundGroupVolume(ESoundGroup::Music, 0.5f);
	CHECK(Fixture.World->GetSoundGroupVolume(ESoundGroup::Music) == 1.0f);
	Fixture.World->SetMasterVolume(0.5f);
	CHECK(Fixture.World->GetMasterVolume() == 1.0f);
	CHECK_FALSE(Fixture.World->LoadAsset<FSoundAsset>("Sounds/Jump.wav").IsValid());
	CHECK_FALSE(Fixture.World->GetInput().IsKeyDown(EKey::Space));
	Fixture.World->QuitGame();
}

TEST_CASE("Gameplay code reads the input, loads assets and quits")
{
	FWorldFixture Fixture;
	bool bQuit = false;
	Fixture.Desc.Quit = [&bQuit]() { bQuit = true; };
	Fixture.Desc.LoadAsset = [](EAssetType Type, std::string_view Path)
	{ return Type == EAssetType::Sound && Path == "Sounds/Jump.wav" ? 5u : InvalidAssetId; };
	Fixture.Start();
	CHECK(&Fixture.World->GetInput() == &Fixture.Input);
	CHECK(Fixture.World->LoadAsset<FSoundAsset>("Sounds/Jump.wav").Id == 5);
	CHECK_FALSE(Fixture.World->LoadAsset<FMeshAsset>("Sounds/Jump.wav").IsValid());
	Fixture.World->QuitGame();
	CHECK(bQuit);
}

TEST_CASE("Gameplay code changes the user interface, whose entities are actors without a class")
{
	FWorldFixture Fixture;
	const FEntity Score = Fixture.Scene.CreateEntity("Score");
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Score);
	Fixture.Scene.GetRegistry().AddComponent<FTextBlockComponent>(Score).Text = "Score: 0";
	Fixture.Scene.GetRegistry().AddComponent<FProgressBarComponent>(Score);
	Fixture.Start();
	Fixture.Tick();

	AActor* Actor = Fixture.World->FindActor("Score");
	REQUIRE(Actor != nullptr);
	Actor->FindComponent<FTextBlockComponent>()->Text = "Score: " + std::to_string(10);
	Actor->FindComponent<FProgressBarComponent>()->Percent = 0.1f;
	Actor->FindComponent<FWidgetComponent>()->bVisible = false;
	CHECK(Fixture.Scene.GetRegistry().GetComponent<FProgressBarComponent>(Score).Percent == 0.1f);
	CHECK(Fixture.Scene.GetRegistry().GetComponent<FTextBlockComponent>(Score).Text == "Score: 10");
	CHECK_FALSE(Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Score).bVisible);
}

TEST_CASE("What the mouse does to a button calls the events of its actor, in the frame it happens in")
{
	FWorldFixture Fixture;
	const FEntity Play = Fixture.Scene.CreateEntity("Play");
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Play).Size = FVector2D(100.0f);
	Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Play);
	const FEntity Menu = Fixture.AddEntity("Menu", {{"TestActor", {}}});
	FWidgetInput Mouse;
	FWidgetPointer Pointer;
	Pointer.ScreenSize = FVector2D(1080.0f);
	Pointer.Position = FVector2D(50.0f);
	Fixture.Desc.WidgetInput = &Mouse;
	Fixture.Start();
	const auto Frame = [&](bool bDown)
	{
		Pointer.bPressed = bDown && !Pointer.bDown;
		Pointer.bReleased = !bDown && Pointer.bDown;
		Pointer.bDown = bDown;
		Mouse.Update(Fixture.Scene, Pointer);
		Fixture.Tick();
	};
	// Nobody listens yet.
	Frame(false);
	Pointer.Position.reset();
	Frame(false);

	std::string Happened;
	const auto Listen = [&Happened](const AActor* Owner, TMulticastDelegate<>& Event, const char* Name)
	{ Event.AddWeakLambda(Owner, [&Happened, Name]() { Happened += std::string(Name) + " "; }); };
	AActor* Button = Fixture.World->FindActor("Play");
	AActor* MenuActor = Fixture.World->FindActor("Menu");
	REQUIRE(Button != nullptr);
	REQUIRE(MenuActor != nullptr);
	Listen(MenuActor, Button->OnHovered, "Hovered");
	Listen(MenuActor, Button->OnUnhovered, "Unhovered");
	Listen(MenuActor, Button->OnPressed, "Pressed");
	Listen(MenuActor, Button->OnReleased, "Released");
	Listen(MenuActor, Button->OnClicked, "Clicked");
	Pointer.Position = FVector2D(50.0f);
	Frame(false);
	CHECK(std::exchange(Happened, "") == "Hovered ");
	Frame(true);
	CHECK(std::exchange(Happened, "") == "Pressed ");
	// Each is told once, also when the world runs without a new frame of the mouse.
	Fixture.Tick();
	CHECK(Happened.empty());
	Frame(false);
	CHECK(std::exchange(Happened, "") == "Released Clicked ");

	// The events end with the actor that listens, and stop when the button goes.
	Fixture.Scene.DestroyEntity(Menu);
	Frame(true);
	CHECK(Happened.empty());
	Button->OnReleased.AddDynamic(Button, &AActor::Destroy);
	Listen(Button, Button->OnClicked, "Clicked");
	Frame(false);
	CHECK(Happened.empty());
	CHECK_FALSE(Fixture.Scene.GetRegistry().IsValid(Play));
	Frame(false);
}

TEST_CASE("While the game is paused, time stands still for actors but not for those that tick even then")
{
	FWorldFixture Fixture;
	const FEntity Door = Fixture.AddEntity("Door", {{"TestActor", {}}, {"RecorderComponent", {}}});
	Fixture.Start();
	Fixture.Tick(0.5);
	ATestActor* Actor = Fixture.Get(Door);
	REQUIRE(Actor != nullptr);
	int32 TimerCalls = 0;
	FTimerHandle Timer;
	Fixture.World->GetTimerManager().SetTimer(Timer, [&TimerCalls]() { ++TimerCalls; }, 1.0f);
	Actor->Recorder->PrimaryComponentTick.bTickEvenWhenPaused = true;
	TakeGameplayEvents();
	URecorderComponent::bRecordTicks = true;

	Fixture.TickPaused(2.0);
	CHECK(TakeGameplayEvents() == FEvents{"Door Recorder.Tick"});
	CHECK(Actor->NumTicks == 1);
	CHECK(TimerCalls == 0);
	CHECK(Fixture.World->GetTimeSeconds() == doctest::Approx(0.5f));
	CHECK(Fixture.World->GetUnpausedTimeSeconds() == doctest::Approx(2.5f));
	CHECK(Fixture.World->GetDeltaSeconds() == 2.0f);

	// What joins or leaves the game meanwhile does so.
	const FEntity Late = Fixture.AddEntity("Late", {{"TestActor", {}}});
	Actor->Destroy();
	Fixture.TickPaused();
	const FEvents Events = TakeGameplayEvents();
	CHECK(std::count(Events.begin(), Events.end(), "Late BeginPlay") == 1);
	CHECK(std::count(Events.begin(), Events.end(), "Door EndPlay Destroyed") == 1);
	CHECK(std::count(Events.begin(), Events.end(), "Late Tick") == 0);
	CHECK(Fixture.Get(Late)->NumTicks == 0);

	Fixture.Tick(0.25);
	CHECK(Fixture.Get(Late)->NumTicks == 1);
	CHECK(Fixture.Get(Late)->LastTick == 0.25f);
	CHECK(TimerCalls == 0);
	Fixture.Tick(0.75);
	CHECK(TimerCalls == 1);
	CHECK(Fixture.World->GetTimeSeconds() == doctest::Approx(1.5f));
}

TEST_CASE("The world asks what runs it to pause, and cannot pause without it")
{
	FWorldFixture Fixture;
	Fixture.Start();
	CHECK_FALSE(Fixture.World->SetGamePaused(true));
	CHECK_FALSE(Fixture.World->IsPaused());

	bool bPaused = false;
	Fixture.Desc.SetPaused = [&bPaused](bool bInPaused) { bPaused = bInPaused; };
	Fixture.Desc.IsPaused = [&bPaused]() { return bPaused; };
	Fixture.Start();
	CHECK(Fixture.World->SetGamePaused(true));
	CHECK(bPaused);
	CHECK(Fixture.World->IsPaused());
	CHECK(Fixture.World->SetGamePaused(false));
	CHECK_FALSE(Fixture.World->IsPaused());
}

TEST_CASE("Buttons are heard of while the game is paused")
{
	FWorldFixture Fixture;
	const FEntity Play = Fixture.Scene.CreateEntity("Play");
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Play).Size = FVector2D(100.0f);
	Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Play);
	FWidgetInput Mouse;
	FWidgetPointer Pointer;
	Pointer.ScreenSize = FVector2D(1080.0f);
	Pointer.Position = FVector2D(50.0f);
	Fixture.Desc.WidgetInput = &Mouse;
	Fixture.Start();
	Fixture.TickPaused();
	int32 NumClicks = 0;
	AActor* Button = Fixture.World->GetActor(Play);
	REQUIRE(Button != nullptr);
	Button->OnClicked.AddWeakLambda(Button, [&NumClicks]() { ++NumClicks; });

	Pointer.bPressed = Pointer.bDown = true;
	Mouse.Update(Fixture.Scene, Pointer);
	Fixture.TickPaused();
	Pointer.bPressed = Pointer.bDown = false;
	Pointer.bReleased = true;
	Mouse.Update(Fixture.Scene, Pointer);
	Fixture.TickPaused();
	CHECK(NumClicks == 1);
}
