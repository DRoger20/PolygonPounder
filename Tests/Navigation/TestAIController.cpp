#include "../Gameplay/BlueprintFixture.h"
#include "NavigationFixture.h"
#include "TestFramework.h"

#include "Gameplay/CharacterMovementComponent.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/MathUtility.h"
#include "Gameplay/World.h"

#include <doctest/doctest.h>

#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
/** A game with the ground of FNavigationFixture, real physics and a nav mesh. */
struct FAIFixture : FNavigationFixture
{
	std::unique_ptr<FPhysicsWorld> Physics;
	FClassRegistry Classes;
	std::unique_ptr<UWorld> World;

	explicit FAIFixture(std::string GameMode = {}, bool bWithNavigation = true)
	{
		FPhysicsWorldDesc PhysicsDesc;
		PhysicsDesc.NumWorkerThreads = 0;
		Physics = FPhysicsWorld::Create(PhysicsDesc);
		REQUIRE(Physics != nullptr);
		for (const UClass* Class : {ATestPawn::StaticClass(),
									ATestCharacter::StaticClass(),
									ATestAIController::StaticClass(),
									ATestGameMode::StaticClass()})
		{
			Classes.Add(Class);
		}
		FWorldDesc Desc;
		Desc.Classes = &Classes;
		Desc.Physics = Physics.get();
		Desc.Navigation = bWithNavigation ? Navigation.get() : nullptr;
		Desc.GameMode = std::move(GameMode);
		World = std::make_unique<UWorld>(Scene, Desc);
	}

	/** A frame as FEngineLoop runs it. */
	void Tick(double Seconds = FixedStep)
	{
		Navigation->Update(Scene, Seconds);
		const int32 NumSteps = std::max(static_cast<int32>(std::lround(Seconds / FixedStep)), 1);
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			Physics->Step(Scene, FixedStep);
			World->FixedUpdate(FixedStep);
		}
		World->Update(Seconds);
	}

	/** Runs the game until something is so, and says after how many seconds; fails if it takes too long. */
	float RunUntil(const std::function<bool()>& Condition, float MaxSeconds = 20.0f, double FrameSeconds = FixedStep)
	{
		float Seconds = 0.0f;
		while (!Condition())
		{
			REQUIRE(Seconds < MaxSeconds);
			Tick(FrameSeconds);
			Seconds += static_cast<float>(FrameSeconds);
		}
		return Seconds;
	}

	/** A character at a place, with a controller of its own, standing on the ground. */
	ACharacter* SpawnCharacter(const FVector& Location)
	{
		if (!Navigation->HasNavMesh())
		{
			Build();
		}
		ACharacter* const Character = World->SpawnActor<ATestCharacter>(Location);
		REQUIRE(Character != nullptr);
		Character->AIControllerClass = ATestAIController::StaticClass();
		Character->SpawnDefaultController();
		REQUIRE(Character->GetController<ATestAIController>() != nullptr);
		Tick();
		Tick();
		return Character;
	}
};

float GetDistance(const FVector& A, const FVector& B)
{
	return glm::distance(glm::vec2(A.x, A.z), glm::vec2(B.x, B.z));
}

/** Runs until a controller has as many results as this, and returns the last. */
EPathFollowingResult
WaitForResult(FAIFixture& Fixture, ATestAIController& Ai, size_t Count = 1, float MaxSeconds = 20.0f)
{
	Fixture.RunUntil([&] { return Ai.Results.size() >= Count; }, MaxSeconds);
	return Ai.Results.back();
}
} // namespace

TEST_CASE("An AI controller walks its character around a wall, and stops at the goal")
{
	for (const double FrameSeconds : {FixedStep, FixedStep * 6.0})
	{
		CAPTURE(FrameSeconds);
		FAIFixture Fixture;
		Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(10.0f, 2.0f, 0.5f));
		ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f, 0.0f, 5.0f));
		ATestAIController& Ai = *Character->GetController<ATestAIController>();
		CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Idle);
		int32 NumHeard = 0;
		Ai.ReceiveMoveCompleted.AddWeakLambda(Character,
											  [&NumHeard](EPathFollowingResult Result)
											  { NumHeard += Result == EPathFollowingResult::Success ? 1 : 0; });

		const FVector Goal(0.0f, 0.0f, -5.0f);
		CHECK(Ai.MoveToLocation(Goal, -1.0f, false) == EPathFollowingRequestResult::RequestSuccessful);
		CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Moving);
		CHECK(Ai.GetImmediateMoveDestination() == Goal);
		CHECK(Ai.GetPath().Points.size() >= 3);
		const float Length = Ai.GetPath().GetLength();
		const float Seconds = Fixture.RunUntil([&Ai] { return !Ai.Results.empty(); }, 20.0f, FrameSeconds);
		CHECK(Ai.Results == std::vector{EPathFollowingResult::Success});
		CHECK(NumHeard == 1);
		CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Idle);
		CHECK(GetDistance(Character->GetActorLocation(), Goal) < 0.1f);
		// At full speed nearly all the way, and it does not slide on.
		CHECK(Seconds < Length / 6.0f + 0.8f);
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Fixture.Tick(FrameSeconds);
		}
		CHECK(GetDistance(Character->GetActorLocation(), Goal) < 0.1f);
		CHECK(Ai.Results.size() == 1);
	}
}

TEST_CASE("It is enough to touch the goal, or to come as near to it as was asked for")
{
	FAIFixture Fixture;
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f));
	ATestAIController& Ai = *Character->GetController<ATestAIController>();
	CHECK(Character->GetSimpleCollisionRadius() == doctest::Approx(0.35f));
	const FVector Goal(6.0f, 0.0f, 0.0f);
	Ai.MoveToLocation(Goal);
	CHECK(WaitForResult(Fixture, Ai) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), Goal) == doctest::Approx(0.4f).epsilon(0.25));

	Ai.MoveToLocation(FVector(0.0f), 2.0f, false);
	CHECK(WaitForResult(Fixture, Ai, 2) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), FVector(0.0f)) == doctest::Approx(2.0f).epsilon(0.1));

	// It is there already: the event comes in the next frame, so that a list of places never calls itself.
	Ai.Results.clear();
	CHECK(Ai.MoveToLocation(FVector(0.0f), 3.0f) == EPathFollowingRequestResult::AlreadyAtGoal);
	CHECK(Ai.Results.empty());
	Fixture.Tick();
	CHECK(Ai.Results == std::vector{EPathFollowingResult::Success});

	// A patrol: each move starts where the last one ended.
	Ai.Results.clear();
	Ai.Places = {FVector(-5.0f, 0.0f, -5.0f), FVector(-5.0f, 0.0f, 5.0f), FVector(5.0f, 0.0f, 5.0f)};
	Ai.MoveToLocation(FVector(5.0f, 0.0f, -5.0f));
	CHECK(WaitForResult(Fixture, Ai, 4) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), FVector(-5.0f, 0.0f, -5.0f)) < 0.5f);
	CHECK(Ai.Results == std::vector(4, EPathFollowingResult::Success));
}

TEST_CASE("A Blueprint can send a character from place to place")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	// Before the world, whose objects have to go first.
	FBlueprintClass Guard(MakeBlueprint(R"({ "Parent": "AIController",
		"Variables": [{ "Name": "Places", "Type": "Vector[]", "Default": [[4, 0, 0], [4, 0, 4], [0, 0, 4]] },
			{ "Name": "Next", "Type": "Int" }, { "Name": "Failed", "Type": "Int" }],
		"Nodes": [
			{ "Id": 1, "Type": "NativeEvent", "Name": "ReceivePossess", "Then": "2" },
			{ "Id": 2, "Type": "Call", "Function": "StartMoveToLocation", "Inputs": { "Destination": "3" } },
			{ "Id": 3, "Type": "ListGet", "Variable": "Places", "Inputs": { "Index": "4" } },
			{ "Id": 4, "Type": "GetVariable", "Variable": "Next" },
			{ "Id": 5, "Type": "NativeEvent", "Name": "OnMoveEnded", "Then": "6" },
			{ "Id": 6, "Type": "Branch", "Inputs": { "Condition": "5.Success" }, "Then": { "True": "7", "False": "13" } },
			{ "Id": 7, "Type": "SetVariable", "Variable": "Next", "Inputs": { "Value": "8" }, "Then": "9" },
			{ "Id": 8, "Type": "AddInt", "Inputs": { "A": "4" }, "Values": { "B": 1 } },
			{ "Id": 9, "Type": "Branch", "Inputs": { "Condition": "10" }, "Then": { "True": "2" } },
			{ "Id": 10, "Type": "Less", "Inputs": { "A": "4", "B": "11" } },
			{ "Id": 11, "Type": "ListLength", "Variable": "Places" },
			{ "Id": 13, "Type": "SetVariable", "Variable": "Failed", "Values": { "Value": 1 } }] })"),
						  "Guard",
						  "Guard.blueprint",
						  *AAIController::StaticClass(),
						  nullptr);
	FAIFixture Fixture;
	REQUIRE(Fixture.Classes.Add(&Guard.GetClass()));
	Guard.Compile({&Fixture.Classes, &Types, nullptr, "Guard"});
	CHECK(Guard.GetProblems().empty());
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f));
	Character->GetController()->UnPossess();
	Character->AIControllerClass = &Guard.GetClass();
	Character->SpawnDefaultController();
	AController* const Controller = Character->GetController();
	REQUIRE(Controller != nullptr);
	const auto GetNumber = [Controller](const char* Name)
	{ return std::get<int32>(Controller->GetClass()->FindProperty(Name)->Get(*Controller)); };
	Fixture.RunUntil([&GetNumber]() { return GetNumber("Next") == 3; });
	CHECK(GetDistance(Character->GetActorLocation(), FVector(0.0f, 0.0f, 4.0f)) < 0.5f);
	CHECK(GetNumber("Failed") == 0);
}

TEST_CASE("It follows an actor that moves, until it touches it")
{
	FAIFixture Fixture;
	Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(10.0f, 2.0f, 0.5f));
	ACharacter* const Hunter = Fixture.SpawnCharacter(FVector(0.0f, 0.0f, 5.0f));
	ACharacter* const Prey = Fixture.SpawnCharacter(FVector(0.0f, 0.0f, -3.0f));
	Prey->GetCharacterMovement()->MaxWalkSpeed = 3.0f;
	ATestAIController& Ai = *Hunter->GetController<ATestAIController>();
	ATestAIController& PreyAi = *Prey->GetController<ATestAIController>();
	PreyAi.MoveToLocation(FVector(15.0f, 0.0f, -15.0f));
	CHECK(Ai.MoveToActor(Prey) == EPathFollowingRequestResult::RequestSuccessful);
	CHECK(WaitForResult(Fixture, Ai) == EPathFollowingResult::Success);
	CHECK(PreyAi.Results.empty());
	CHECK(GetDistance(Hunter->GetActorLocation(), Prey->GetActorLocation()) == doctest::Approx(0.75f).epsilon(0.1));

	// The prey goes for good.
	Ai.MoveToActor(Prey, 0.0f, false);
	Prey->Destroy();
	CHECK(WaitForResult(Fixture, Ai, 2) == EPathFollowingResult::Aborted);
	CHECK(Ai.MoveToActor(nullptr) == EPathFollowingRequestResult::Failed);
	CHECK(Ai.MoveToActor(Hunter) == EPathFollowingRequestResult::Failed);
}

TEST_CASE("A move that cannot get to its goal says so")
{
	FAIFixture Fixture;
	// An island with nothing leading up to it.
	Fixture.AddBox(glm::vec3(8.0f, 1.0f, 0.0f), glm::vec3(6.0f, 2.0f, 6.0f));
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f));
	ATestAIController& Ai = *Character->GetController<ATestAIController>();
	const FVector Island(8.0f, 2.0f, 0.0f);
	CHECK(Ai.MoveToLocation(Island, -1.0f, true, true, false) == EPathFollowingRequestResult::Failed);
	CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Idle);
	CHECK(Ai.MoveToLocation(Island) == EPathFollowingRequestResult::RequestSuccessful);
	CHECK(Ai.GetPath().bPartial);
	CHECK(WaitForResult(Fixture, Ai) == EPathFollowingResult::Blocked);
	CHECK(Character->GetActorLocation().x > 4.0f);
	CHECK(Ai.MoveToLocation(FVector(500.0f, 0.0f, 0.0f)) == EPathFollowingRequestResult::Failed);
	CHECK(Ai.MoveToLocation(FVector(std::nanf(""))) == EPathFollowingRequestResult::Failed);
	Fixture.Tick();
	CHECK(Ai.Results.size() == 1);

	// Straight on, without a path, into the island.
	CHECK(Ai.MoveToLocation(FVector(15.0f, 0.0f, 0.0f), -1.0f, true, false) ==
		  EPathFollowingRequestResult::RequestSuccessful);
	CHECK(WaitForResult(Fixture, Ai, 2) == EPathFollowingResult::Blocked);
	CHECK(Character->GetActorLocation().x < 5.0f);

	// Given up, and replaced: only giving up is told.
	Ai.Results.clear();
	Ai.MoveToLocation(FVector(-10.0f, 0.0f, 0.0f));
	Ai.MoveToLocation(FVector(-10.0f, 0.0f, 5.0f));
	CHECK(Ai.Results.empty());
	Ai.StopMovement();
	Ai.StopMovement();
	CHECK(Ai.Results == std::vector{EPathFollowingResult::Aborted});
	CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Idle);

	// Without its pawn there is nothing to move.
	Ai.MoveToLocation(FVector(-10.0f, 0.0f, 0.0f));
	Ai.UnPossess();
	Fixture.Tick();
	CHECK(Ai.Results == std::vector(2, EPathFollowingResult::Aborted));
	CHECK(Ai.MoveToLocation(FVector(0.0f)) == EPathFollowingRequestResult::Failed);
}

TEST_CASE("It takes another way when a wall appears or something pushes it off its path")
{
	FAIFixture Fixture;
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f, 0.0f, 8.0f));
	ATestAIController& Ai = *Character->GetController<ATestAIController>();
	const FVector Goal(0.0f, 0.0f, -8.0f);
	Ai.MoveToLocation(Goal);
	CHECK(Ai.GetPath().GetLength() == doctest::Approx(16.0f).epsilon(0.01));
	Fixture.RunUntil([Character] { return Character->GetActorLocation().z < 5.0f; });
	Fixture.AddBox(glm::vec3(2.0f, 1.0f, 0.0f), glm::vec3(10.0f, 2.0f, 0.5f));
	Fixture.RunUntil([&Ai] { return Ai.GetPath().GetLength() > 14.0f && Ai.GetPath().Points[1].x < -2.0f; }, 1.0f);
	CHECK(WaitForResult(Fixture, Ai) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), Goal) < 0.5f);

	// Set down on the other side of the wall while it goes along this one.
	Ai.MoveToLocation(FVector(10.0f, 0.0f, -8.0f));
	Fixture.Tick();
	Character->SetActorLocation(FVector(0.0f, 0.0f, 3.0f));
	CHECK(WaitForResult(Fixture, Ai, 2) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), FVector(10.0f, 0.0f, -8.0f)) < 0.5f);
}

TEST_CASE("Characters get past each other, and around one that stands in the way")
{
	FAIFixture Fixture;
	// A corridor 2 m wide, with one coming from each end.
	Fixture.AddBox(glm::vec3(0.0f, 1.0f, -1.25f), glm::vec3(8.0f, 2.0f, 0.5f));
	Fixture.AddBox(glm::vec3(0.0f, 1.0f, 1.25f), glm::vec3(8.0f, 2.0f, 0.5f));
	ACharacter* const First = Fixture.SpawnCharacter(FVector(-6.0f, 0.0f, 0.0f));
	ACharacter* const Second = Fixture.SpawnCharacter(FVector(6.0f, 0.0f, 0.0f));
	ATestAIController& FirstAi = *First->GetController<ATestAIController>();
	ATestAIController& SecondAi = *Second->GetController<ATestAIController>();
	FirstAi.MoveToLocation(FVector(6.0f, 0.0f, 0.0f));
	SecondAi.MoveToLocation(FVector(-6.0f, 0.0f, 0.0f));
	CHECK(WaitForResult(Fixture, FirstAi, 1, 3.5f) == EPathFollowingResult::Success);
	CHECK(WaitForResult(Fixture, SecondAi, 1, 0.5f) == EPathFollowingResult::Success);

	// One stands beside the wall: the way is on its other side.
	First->SetActorLocation(FVector(0.0f, 0.0f, 0.55f));
	SecondAi.MoveToLocation(FVector(6.0f, 0.0f, 0.55f));
	CHECK(WaitForResult(Fixture, SecondAi, 2, 3.5f) == EPathFollowingResult::Success);
	CHECK(GetDistance(First->GetActorLocation(), FVector(0.0f, 0.0f, 0.55f)) < 0.3f);

	// Many that all go to the other side of a circle.
	std::vector<ATestAIController*> Crowd;
	std::vector<FVector> Goals;
	constexpr int32 NumCharacters = 10;
	for (int32 Index = 0; Index < NumCharacters; ++Index)
	{
		const float Angle = static_cast<float>(Index) / static_cast<float>(NumCharacters) * 2.0f * FMath::Pi;
		const FVector Offset(std::cos(Angle) * 6.0f, 0.0f, std::sin(Angle) * 6.0f);
		const FVector Center(0.0f, 0.0f, 11.0f);
		Crowd.push_back(Fixture.SpawnCharacter(Center + Offset)->GetController<ATestAIController>());
		Goals.push_back(Center - Offset);
	}
	for (size_t Index = 0; Index < Crowd.size(); ++Index)
	{
		CHECK(Crowd[Index]->MoveToLocation(Goals[Index]) == EPathFollowingRequestResult::RequestSuccessful);
	}
	for (size_t Index = 0; Index < Crowd.size(); ++Index)
	{
		CAPTURE(Index);
		CHECK(WaitForResult(Fixture, *Crowd[Index], 1, 8.0f) == EPathFollowingResult::Success);
	}
}

TEST_CASE("It looks where it goes, or at its focus, and turns no faster than it can")
{
	FAIFixture Fixture;
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f));
	ATestAIController& Ai = *Character->GetController<ATestAIController>();
	Ai.RotationRate = 90.0f;
	// To the right, which is a quarter turn: one second.
	Ai.MoveToLocation(FVector(12.0f, 0.0f, 0.0f));
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Fixture.Tick();
	}
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-45.0f).epsilon(0.05));
	for (int32 Frame = 0; Frame < 40; ++Frame)
	{
		Fixture.Tick();
	}
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-90.0f).epsilon(0.01));

	Ai.RotationRate = 100000.0f;
	const FEntity Tower = Fixture.Scene.CreateEntity("Tower");
	Fixture.Transform(Tower).Position = glm::vec3(0.0f, 5.0f, 20.0f);
	Ai.SetFocus(Fixture.World->GetActor(Tower));
	CHECK(Ai.GetFocusActor() == Fixture.World->GetActor(Tower));
	Fixture.Tick();
	const auto GetYawTo = [Character](const FVector& Point)
	{
		const FVector Way = Point - Character->GetActorLocation();
		return FMath::RadiansToDegrees(std::atan2(-Way.x, -Way.z));
	};
	CHECK(std::abs(FMath::FindDeltaAngleDegrees(Character->GetActorRotation().Yaw,
												GetYawTo(FVector(0.0f, 0.0f, 20.0f)))) < 1.0f);
	CHECK(Ai.GetControlRotation().Pitch > 5.0f);
	CHECK(Character->GetActorRotation().Pitch == doctest::Approx(0.0f));
	CHECK(Ai.GetMoveStatus() == EPathFollowingStatus::Moving);

	Ai.SetFocalPoint(FVector(0.0f, 0.0f, -20.0f));
	CHECK(Ai.GetFocusActor() == nullptr);
	Fixture.Tick();
	CHECK(std::abs(FMath::FindDeltaAngleDegrees(Character->GetActorRotation().Yaw,
												GetYawTo(FVector(0.0f, 0.0f, -20.0f)))) < 1.0f);
	Ai.ClearFocus();
	Fixture.Tick();
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-90.0f).epsilon(0.01));
	CHECK(Ai.GetControlRotation().Pitch == doctest::Approx(0.0f));
}

TEST_CASE("Pawns get the controller they name, which goes with them")
{
	FAIFixture Fixture("TestGameMode");
	const auto AddPawn = [&Fixture](const char* Name, std::vector<FScriptField> Fields)
	{
		const FEntity Entity = Fixture.Scene.CreateEntity(Name);
		Fixture.Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = {
			{"TestPawn", std::move(Fields)}};
		return Entity;
	};
	const FEntity Hero =
		AddPawn("Hero", {{"AutoPossessPlayer", true}, {"AIControllerClass", std::string("TestAIController")}});
	const FEntity Guard = AddPawn("Guard", {{"AIControllerClass", std::string("TestAIController")}});
	const FEntity Statue = AddPawn("Statue", {});
	Fixture.Tick();
	UWorld& World = *Fixture.World;
	const auto GetPawn = [&World](FEntity Entity) { return Cast<ATestPawn>(World.GetActor(Entity)); };
	const auto CountControllers = [&World] { return World.GetAllActorsOfClass<AAIController>().size(); };
	CHECK(GetPawn(Hero)->IsPlayerControlled());
	CHECK(GetPawn(Statue)->GetController() == nullptr);
	ATestAIController* const Ai = GetPawn(Guard)->GetController<ATestAIController>();
	REQUIRE(Ai != nullptr);
	CHECK(Ai->GetPawn() == GetPawn(Guard));
	CHECK(CountControllers() == 1);

	// The player takes the guard: its controller has nothing left to do. Then the guard gets a new one.
	APlayerController* const Player = World.GetFirstPlayerController();
	Player->Possess(GetPawn(Guard));
	CHECK(GetPawn(Guard)->IsPlayerControlled());
	CHECK(CountControllers() == 0);
	Fixture.Tick();
	GetPawn(Hero)->SpawnDefaultController();
	GetPawn(Guard)->SpawnDefaultController();
	GetPawn(Statue)->SpawnDefaultController();
	CHECK(CountControllers() == 1);
	CHECK(GetPawn(Hero)->GetController<AAIController>() != nullptr);

	// With the pawn, its controller goes; one that a game made by itself stays.
	GetPawn(Hero)->Destroy();
	CHECK(CountControllers() == 0);
	AAIController* const Own = World.SpawnActor<ATestAIController>();
	Own->Possess(GetPawn(Statue));
	GetPawn(Statue)->Destroy();
	CHECK(Own->GetPawn() == nullptr);
	Fixture.Tick();
	CHECK(CountControllers() == 1);
}

TEST_CASE("Without a nav mesh, AI controllers can go straight")
{
	FAIFixture Fixture({}, false);
	ACharacter* const Character = Fixture.SpawnCharacter(FVector(0.0f));
	ATestAIController& Ai = *Character->GetController<ATestAIController>();
	CHECK(Fixture.World->GetNavigationSystem() == nullptr);
	CHECK(Ai.MoveToLocation(FVector(3.0f, 0.0f, 0.0f)) == EPathFollowingRequestResult::Failed);
	CHECK(Ai.MoveToLocation(FVector(3.0f, 0.0f, 0.0f), -1.0f, false, false) ==
		  EPathFollowingRequestResult::RequestSuccessful);
	CHECK(WaitForResult(Fixture, Ai) == EPathFollowingResult::Success);
	CHECK(GetDistance(Character->GetActorLocation(), FVector(3.0f, 0.0f, 0.0f)) < 0.1f);
}
