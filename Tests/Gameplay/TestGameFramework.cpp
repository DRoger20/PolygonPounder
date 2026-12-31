#include "../LogCapture.h"
#include "Gameplay/CharacterMovementComponent.h"
#include "Gameplay/DefaultPawn.h"
#include "Gameplay/PlayerStart.h"
#include "Gameplay/SpringArmComponent.h"
#include "TestFramework.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// The game framework: game mode, player controller, pawns and characters.

namespace
{
/** A world with the test game mode, and input mappings for its pawn. */
struct FGameFixture : FWorldFixture
{
	FGameFixture()
	{
		Desc.GameMode = "TestGameMode";
		Desc.PlayerInput.Axes = {{"MoveForward", "W", 1.0f},
								 {"MoveForward", "S", -1.0f},
								 {"Turn", "MouseX", 1.0f},
								 {"LookUp", "MouseY", -1.0f}};
		Desc.PlayerInput.Actions = {{"Fire", "Space"}, {"Jump", "Space"}};
	}

	/** Moves the mouse by a number of pixels, in one input frame. */
	void MoveMouse(double X, double Y)
	{
		Input.BeginFrame();
		Input.SetCursorPosition({100.0, 100.0});
		Input.BeginFrame();
		Input.SetCursorPosition({100.0 + X, 100.0 + Y});
	}
};

/** Where an event is in the list, or its size if it is not. */
size_t IndexOf(const std::vector<std::string>& Events, std::string_view Event)
{
	return static_cast<size_t>(std::find(Events.begin(), Events.end(), Event) - Events.begin());
}

FEntity AddPlayerStart(FScene& Scene, const FVector& Position, float Yaw)
{
	const FEntity Entity = Scene.CreateEntity("Start");
	Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes = {{"PlayerStart", {}}};
	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = Position;
	Transform.Rotation = FRotator(0.0f, Yaw, 0.0f).Quaternion();
	return Entity;
}
} // namespace

TEST_CASE("Without a game mode, nothing is made for the player")
{
	FWorldFixture Fixture;
	Fixture.AddEntity("Door", {{"TestActor", {}}});
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.World->GetAuthGameMode() == nullptr);
	CHECK(Fixture.World->GetFirstPlayerController() == nullptr);
	CHECK(Fixture.World->GetPlayerPawn() == nullptr);
	CHECK(Fixture.World->GetAllActorsOfClass<AActor>().size() == 1);
	CHECK(Fixture.Scene.GetActiveCamera().IsNull());
}

TEST_CASE("The game mode gives the player a pawn at the player start before anything begins to play")
{
	FGameFixture Fixture;
	AddPlayerStart(Fixture.Scene, FVector(1.0f, 0.0f, 2.0f), 90.0f);
	Fixture.AddEntity("Door", {{"TestActor", {}}});
	Fixture.Start();
	CHECK(Fixture.World->GetAuthGameMode() == nullptr);
	Fixture.Tick();

	AGameModeBase* GameMode = Fixture.World->GetAuthGameMode();
	REQUIRE(Cast<ATestGameMode>(GameMode) != nullptr);
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	REQUIRE(Player != nullptr);
	CHECK(Player->IsLocalPlayerController());
	ATestPawn* Pawn = Cast<ATestPawn>(Fixture.World->GetPlayerPawn());
	REQUIRE(Pawn != nullptr);
	CHECK(Pawn->GetController() == Player);
	CHECK(Pawn->IsPlayerControlled());
	CHECK(Player->GetPawn() == Pawn);
	CHECK(Player->GetPawn<ATestPawn>() == Pawn);
	CHECK(Player->GetViewTarget() == Pawn);
	CheckNear(Pawn->GetActorLocation(), FVector(1.0f, 0.0f, 2.0f));
	CHECK(Pawn->GetActorRotation().Yaw == doctest::Approx(90.0f));
	CHECK(Player->GetControlRotation().Yaw == doctest::Approx(90.0f));
	CHECK(Pawn->GetInputComponent() != nullptr);
	CHECK(Pawn->GetInputComponent()->HasBindings());

	// Unreal's order: the pawn is possessed and its input bound before anything plays, the scene's actors first.
	const std::vector<std::string> Events = TakeGameplayEvents();
	REQUIRE(Events.size() >= 2);
	CHECK(Events[0] == "TestPawn SetupPlayerInputComponent");
	CHECK(Events[1] == "TestPawn PossessedBy PlayerController");
	CHECK(IndexOf(Events, "Door BeginPlay") < IndexOf(Events, "TestGameMode BeginPlay"));
	CHECK(IndexOf(Events, "TestGameMode BeginPlay") < IndexOf(Events, "TestPawn BeginPlay"));
	CHECK(IndexOf(Events, "TestPawn BeginPlay") < Events.size());
}

TEST_CASE("The player's controller captures the mouse unless it shows the cursor, and without one nobody does")
{
	std::vector<bool> Requests;
	{
		FWorldFixture Fixture;
		Fixture.Desc.CaptureMouse = [&Requests](bool bCaptured) { Requests.push_back(bCaptured); };
		Fixture.Start();
		Fixture.Tick();
		CHECK(Requests == std::vector<bool>{false});
	}
	Requests.clear();
	FGameFixture Fixture;
	Fixture.Desc.CaptureMouse = [&Requests](bool bCaptured) { Requests.push_back(bCaptured); };
	Fixture.Start();
	Fixture.Tick();
	CHECK(Requests == std::vector<bool>{true});
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	REQUIRE(Player != nullptr);
	Player->bShowMouseCursor = true;
	Fixture.Tick();
	CHECK(Requests == std::vector<bool>{true, false});
	Player->bShowMouseCursor = false;
	Fixture.Tick();
	CHECK(Requests == std::vector<bool>{true, false, true});
	// A controller that goes leaves nobody to want it.
	Player->Destroy();
	Fixture.Tick();
	CHECK(Requests.back() == false);
}

TEST_CASE("A pawn of the scene that is to be the player's is possessed instead of a new one")
{
	FGameFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	AddPlayerStart(Fixture.Scene, FVector(5.0f, 0.0f, 0.0f), 0.0f);
	const FEntity Other = Fixture.AddEntity("Other", {{"TestPawn", {}}});
	const FEntity Hero = Fixture.AddEntity("Hero", {{"TestPawn", {{"AutoPossessPlayer", true}}}});
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.World->GetPlayerPawn() == Fixture.World->GetActor(Hero));
	CHECK(Cast<APawn>(Fixture.World->GetActor(Other))->GetController() == nullptr);
	// The game mode's own pawn class is not made.
	CHECK(Fixture.World->GetAllActorsOfClass<ADefaultPawn>().empty());
	CHECK(Fixture.World->GetAllActorsOfClass<APlayerController>().size() == 1);
}

TEST_CASE("A game mode that is no game mode class is said, and the game plays without one")
{
	struct FCase
	{
		const char* GameMode;
		const char* Message;
	};
	const FCase Cases[] = {
		{"Nobody", "The game mode Nobody is no C++ class of the game"},
		{"TestActor", "The game mode TestActor is no game mode (AGameModeBase)"},
	};
	for (const FCase& Case : Cases)
	{
		CAPTURE(Case.GameMode);
		FGameFixture Fixture;
		Fixture.Desc.GameMode = Case.GameMode;
		FScopedLogCapture Log;
		Fixture.Start();
		Fixture.Tick();
		Fixture.Tick();
		CHECK(Log.Count(Case.Message) == 1);
		CHECK(Fixture.World->GetAuthGameMode() == nullptr);
		CHECK(Fixture.World->GetFirstPlayerController() == nullptr);
	}
}

TEST_CASE("The player's keys reach the pawn's bindings through the project's mappings")
{
	FGameFixture Fixture;
	Fixture.Start();
	Fixture.Tick();
	ATestPawn* Pawn = Cast<ATestPawn>(Fixture.World->GetPlayerPawn());
	REQUIRE(Pawn != nullptr);
	CHECK(Pawn->LastForward == 0.0f);

	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	CHECK(Pawn->LastForward == 1.0f);
	CHECK(Pawn->NumFired == 1);
	CHECK(Pawn->GetInputComponent()->GetAxisValue("MoveForward") == 1.0f);
	// Movement input waits for what moves the pawn, which a plain pawn does not have.
	CheckNear(Pawn->GetPendingMovementInputVector(), Pawn->GetActorForwardVector());
	CheckNear(Pawn->ConsumeMovementInputVector(), Pawn->GetActorForwardVector());
	CheckNear(Pawn->GetLastMovementInputVector(), Pawn->GetActorForwardVector());
	CHECK(Pawn->GetPendingMovementInputVector() == FVector(0.0f));

	// Held keys do not fire again; the axes go on.
	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::S, true);
	Fixture.Tick();
	CHECK(Pawn->LastForward == 0.0f);
	CHECK(Pawn->NumFired == 1);
	CHECK(Pawn->NumStopped == 0);

	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::Space, false);
	Fixture.Input.SetKey(EKey::W, false);
	Fixture.Tick();
	CHECK(Pawn->NumStopped == 1);
	CHECK(Pawn->LastForward == -1.0f);

	// The controller asks for keys of its own.
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	CHECK(Player->IsInputKeyDown(EKey::S));
	CHECK_FALSE(Player->IsInputKeyDown(EKey::W));
	CHECK(Player->WasInputKeyJustReleased(EKey::W));
	CHECK(Player->GetInputKeyValue(EKey::S) == 1.0f);
	CHECK_FALSE(Player->WasInputKeyJustPressed(FKey(EMouseButton::Left)));
}

TEST_CASE("A pawn whose input is disabled hears nothing, while its controller's own bindings go on")
{
	FGameFixture Fixture;
	Fixture.Start();
	Fixture.Tick();
	ATestPawn* Pawn = Cast<ATestPawn>(Fixture.World->GetPlayerPawn());
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	REQUIRE(Pawn != nullptr);
	REQUIRE(Player->GetInputComponent() != nullptr);
	int32 NumClosed = 0;
	Player->GetInputComponent()->BindKey(EKey::Space, IE_Pressed, [&NumClosed]() { ++NumClosed; });
	CHECK(Pawn->InputEnabled());
	Pawn->DisableInput(Player);
	CHECK_FALSE(Pawn->InputEnabled());
	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	CHECK(Pawn->LastForward == 0.0f);
	CHECK(Pawn->NumFired == 0);
	CHECK(NumClosed == 1);

	Pawn->EnableInput(nullptr);
	Fixture.Input.BeginFrame();
	Fixture.Tick();
	CHECK(Pawn->LastForward == 1.0f);

	// Only the controller that has the pawn decides.
	APlayerController* Other = Fixture.World->SpawnActor<APlayerController>(FVector(0.0f));
	REQUIRE(Other != nullptr);
	Pawn->DisableInput(Other);
	CHECK(Pawn->InputEnabled());
}

TEST_CASE("While the game is paused, only the bindings that ask for it are called, and nothing turns")
{
	FGameFixture Fixture;
	Fixture.Start();
	Fixture.Tick();
	ATestPawn* Pawn = Cast<ATestPawn>(Fixture.World->GetPlayerPawn());
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	REQUIRE(Pawn != nullptr);
	int32 NumToggled = 0;
	Player->GetInputComponent()->BindKey(EKey::P, IE_Pressed, [&NumToggled]() { ++NumToggled; }).bExecuteWhenPaused =
		true;
	int32 NumShown = 0;
	Player->GetInputComponent()->BindKey(EKey::P, IE_Pressed, [&NumShown]() { ++NumShown; });
	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	CHECK(Pawn->LastForward == 1.0f);
	CHECK(Pawn->NumFired == 1);
	const FRotator Before = Player->GetControlRotation();
	const FVector Moved = Pawn->ConsumeMovementInputVector();

	Fixture.MoveMouse(30.0, -20.0);
	Fixture.Input.SetKey(EKey::P, true);
	Fixture.Input.SetKey(EKey::Space, false);
	Player->AddYawInput(50.0f);
	Fixture.TickPaused();
	CHECK(NumToggled == 1);
	CHECK(NumShown == 0);
	CHECK(Pawn->NumStopped == 0);
	CHECK(Player->GetControlRotation().Yaw == Before.Yaw);
	CHECK(Player->GetControlRotation().Pitch == Before.Pitch);
	CHECK(Pawn->GetPendingMovementInputVector() == FVector(0.0f));
	CHECK(Moved != FVector(0.0f));

	// The turn asked for meanwhile is lost, but not that the pawn's key came up.
	Fixture.Input.BeginFrame();
	Fixture.Tick();
	CHECK(Player->GetControlRotation().Yaw == Before.Yaw);
	CHECK(Pawn->NumStopped == 1);
	CHECK(Pawn->LastForward == 1.0f);
}

TEST_CASE("A pawn hears that a key came up while its input was disabled")
{
	FGameFixture Fixture;
	Fixture.Start();
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	ATestPawn* Pawn = Cast<ATestPawn>(Fixture.World->GetPlayerPawn());
	REQUIRE(Pawn != nullptr);
	CHECK(Pawn->NumFired == 1);
	Pawn->DisableInput(Fixture.World->GetFirstPlayerController());
	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::Space, false);
	Fixture.Tick();
	CHECK(Pawn->NumStopped == 0);
	Fixture.Input.BeginFrame();
	Pawn->EnableInput(Fixture.World->GetFirstPlayerController());
	Fixture.Tick();
	CHECK(Pawn->NumStopped == 1);
	Fixture.Tick();
	CHECK(Pawn->NumStopped == 1);
}

TEST_CASE("The mouse turns the control rotation and the pawn, and the camera below the pawn looks along")
{
	FGameFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	const FEntity Hero = Fixture.AddEntity("Hero", {{"TestPawn", {{"AutoPossessPlayer", true}}}});
	const FEntity Eyes = Fixture.Scene.CreateEntity("Eyes");
	Fixture.Scene.SetParent(Eyes, Hero);
	Fixture.Scene.GetRegistry().AddComponent<FCameraComponent>(Eyes);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Eyes).Position = FVector(0.0f, 1.6f, 0.0f);
	// Another camera first in the scene, which the player does not look through.
	Fixture.Scene.GetRegistry().AddComponent<FCameraComponent>(Fixture.Scene.CreateEntity("Overview"));
	Fixture.Start();
	Fixture.Tick();
	CHECK(Fixture.Scene.GetActiveCamera() == Eyes);
	CHECK(Fixture.Scene.FindViewCamera() == Eyes);

	// Right and up: yaw turns right (down from 0), pitch looks up.
	Fixture.MoveMouse(30.0, -20.0);
	Fixture.Tick();
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	CHECK(Player->GetControlRotation().Yaw == doctest::Approx(-30.0f));
	CHECK(Player->GetControlRotation().Pitch == doctest::Approx(20.0f));
	AActor* Pawn = Fixture.World->GetActor(Hero);
	CHECK(Pawn->GetActorRotation().Yaw == doctest::Approx(-30.0f));
	CHECK(Pawn->GetActorRotation().Pitch == doctest::Approx(0.0f).epsilon(0.001));
	const FRotator Looking = Fixture.World->GetActor(Eyes)->GetActorRotation();
	CHECK(Looking.Yaw == doctest::Approx(-30.0f));
	CHECK(Looking.Pitch == doctest::Approx(20.0f));

	// Pitch stops short of straight up, and the scales count.
	Player->InputYawScale = 2.0f;
	Fixture.MoveMouse(10.0, -500.0);
	Fixture.Tick();
	CHECK(Player->GetControlRotation().Pitch == doctest::Approx(89.0f));
	CHECK(Player->GetControlRotation().Yaw == doctest::Approx(-50.0f));

	// Without its controller's yaw, the pawn keeps facing its way.
	Cast<APawn>(Pawn)->bUseControllerRotationYaw = false;
	Fixture.MoveMouse(-25.0, 0.0);
	Fixture.Tick();
	CHECK(Player->GetControlRotation().Yaw == doctest::Approx(0.0f).epsilon(0.001));
	CHECK(Pawn->GetActorRotation().Yaw == doctest::Approx(-50.0f));
}

TEST_CASE("A spring arm holds the camera behind the pawn, turning with the controller, shortened by walls")
{
	FGameFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	FScene& Scene = Fixture.Scene;
	const FEntity Hero = Fixture.AddEntity("Hero", {{"TestPawn", {{"AutoPossessPlayer", true}}}});
	Scene.GetRegistry().GetComponent<FTransformComponent>(Hero).Position = FVector(2.0f, 0.0f, 0.0f);
	const FEntity Boom = Fixture.AddEntity(
		"Boom", {{"SpringArmComponent", {{"TargetArmLength", 4.0f}, {"UsePawnControlRotation", true}}}});
	Scene.SetParent(Boom, Hero);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Boom).Position = FVector(0.0f, 1.5f, 0.0f);
	const FEntity Camera = Scene.CreateEntity("Camera");
	Scene.SetParent(Camera, Boom);
	Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	const FEntity Wall = Scene.CreateEntity("Wall");
	Fixture.Start();
	Fixture.Tick();

	AActor* BoomActor = Fixture.World->GetActor(Boom);
	AActor* CameraActor = Fixture.World->GetActor(Camera);
	USpringArmComponent* Arm = BoomActor->FindComponentByClass<USpringArmComponent>();
	REQUIRE(Arm != nullptr);
	CHECK(Arm->GetOwningPawn() == Fixture.World->GetActor(Hero));
	CHECK(Scene.GetActiveCamera() == Camera);
	// Behind the boom (+Z, as cameras look along -Z), looking at it.
	CheckNear(CameraActor->GetActorLocation(), FVector(2.0f, 1.5f, 4.0f));
	CHECK(Arm->GetArmLength() == doctest::Approx(4.0f));
	// Nothing in the way: the trace went the arm's length, ignoring the pawn.
	CheckNear(Fixture.Physics.RayEnd, FVector(2.0f, 1.5f, 4.0f));
	CHECK(Fixture.Physics.RayIgnored == Hero);

	// The mouse turns the arm around the boom, and the camera turns with it rather than with the controller.
	Fixture.MoveMouse(30.0, -20.0);
	Fixture.Tick();
	// The mouse moves no more from here on.
	Fixture.Input.BeginFrame();
	const FRotator Control = Fixture.World->GetFirstPlayerController()->GetControlRotation();
	CHECK(Control.Yaw == doctest::Approx(-30.0f));
	CHECK(Control.Pitch == doctest::Approx(20.0f));
	const FVector BoomLocation(2.0f, 1.5f, 0.0f);
	CheckNear(CameraActor->GetActorLocation(), BoomLocation + Control.Quaternion() * FVector(0.0f, 0.0f, 4.0f));
	CheckNear(Arm->GetSocketLocation(), CameraActor->GetActorLocation());
	CHECK(CameraActor->GetActorRotation().Yaw == doctest::Approx(-30.0f));
	CHECK(CameraActor->GetActorRotation().Pitch == doctest::Approx(20.0f));

	// A wall 2.5 m behind the boom: the camera stays in front of it by the probe's size.
	Fixture.Physics.Hit.Entity = Wall;
	Fixture.Physics.Hit.Distance = 2.5f;
	Fixture.Tick();
	CHECK(Arm->GetArmLength() == doctest::Approx(2.5f - Arm->ProbeSize));
	CHECK(glm::distance(CameraActor->GetActorLocation(), BoomLocation) == doctest::Approx(2.5f - Arm->ProbeSize));
	Arm->bDoCollisionTest = false;
	Fixture.Tick();
	CHECK(Arm->GetArmLength() == doctest::Approx(4.0f));
	Fixture.Physics.Hit.Entity = NullEntity;

	// Over the shoulder: the end of the arm moves along the boom's own axes.
	Arm->SocketOffset = FVector(0.5f, 0.25f, 0.0f);
	Fixture.Tick();
	CheckNear(CameraActor->GetActorLocation(), BoomLocation + Control.Quaternion() * FVector(0.5f, 0.25f, 4.0f));
	Arm->SocketOffset = FVector(0.0f);

	// Without the controller's rotation, the boom keeps its own below the pawn.
	Arm->bUsePawnControlRotation = false;
	BoomActor->SetActorRotation(FRotator(0.0f, 90.0f, 0.0f));
	Fixture.Tick();
	CheckNear(CameraActor->GetActorLocation(), BoomLocation + FVector(4.0f, 0.0f, 0.0f));

	// A lagging camera follows the pawn's moves smoothly.
	Arm->bEnableCameraLag = true;
	Arm->CameraLagSpeed = 5.0f;
	Fixture.Tick(0.1);
	Fixture.World->GetActor(Hero)->AddActorWorldOffset(FVector(0.0f, 0.0f, -10.0f));
	Fixture.Tick(0.1);
	CheckNear(CameraActor->GetActorLocation(), BoomLocation + FVector(4.0f, 0.0f, -5.0f));
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Fixture.Tick(0.1);
	}
	CheckNear(CameraActor->GetActorLocation(), BoomLocation + FVector(4.0f, 0.0f, -10.0f));
}

TEST_CASE("Controllers possess pawns, let go of them, and take them from one another")
{
	FGameFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	const FEntity First = Fixture.AddEntity("First", {{"TestPawn", {{"AutoPossessPlayer", true}}}});
	const FEntity Second = Fixture.AddEntity("Second", {{"TestPawn", {}}});
	Fixture.Start();
	Fixture.Tick();
	APlayerController* Player = Fixture.World->GetFirstPlayerController();
	ATestPawn* FirstPawn = Cast<ATestPawn>(Fixture.World->GetActor(First));
	ATestPawn* SecondPawn = Cast<ATestPawn>(Fixture.World->GetActor(Second));
	REQUIRE(Player->GetPawn() == FirstPawn);
	TakeGameplayEvents();

	Player->Possess(SecondPawn);
	CHECK(Player->GetPawn() == SecondPawn);
	CHECK(FirstPawn->GetController() == nullptr);
	CHECK_FALSE(FirstPawn->GetInputComponent()->HasBindings());
	CHECK(SecondPawn->GetController() == Player);
	CHECK(Player->GetViewTarget() == SecondPawn);
	CHECK(TakeGameplayEvents() == std::vector<std::string>{"First UnPossessed",
														   "Second SetupPlayerInputComponent",
														   "Second PossessedBy PlayerController"});
	// Possessing it again changes nothing.
	Player->Possess(SecondPawn);
	CHECK(TakeGameplayEvents().empty());

	// Another controller takes it.
	AController* Ai = Fixture.World->SpawnActor<AController>();
	REQUIRE(Ai != nullptr);
	CHECK_FALSE(Ai->IsLocalPlayerController());
	Ai->Possess(SecondPawn);
	CHECK(Player->GetPawn() == nullptr);
	CHECK(Player->GetViewTarget() == nullptr);
	CHECK(SecondPawn->GetController() == Ai);
	CHECK_FALSE(SecondPawn->IsPlayerControlled());
	// Only the player's controller binds input.
	CHECK_FALSE(SecondPawn->GetInputComponent()->HasBindings());

	Ai->UnPossess();
	CHECK(SecondPawn->GetController() == nullptr);
	Ai->UnPossess();
	Player->Possess(nullptr);
	CHECK(Player->GetPawn() == nullptr);

	// A pawn that goes leaves its controller without one, and a controller that goes leaves the world without one.
	Player->Possess(FirstPawn);
	FirstPawn->Destroy();
	Fixture.Tick();
	CHECK(Player->GetPawn() == nullptr);
	CHECK(Fixture.World->GetPlayerPawn() == nullptr);
	Player->Destroy();
	Fixture.Tick();
	CHECK(Fixture.World->GetFirstPlayerController() == nullptr);
}

TEST_CASE("The default pawn flies where the player looks, through a camera of its own")
{
	FWorldFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	Fixture.Start();
	Fixture.Tick();
	ADefaultPawn* Pawn = Cast<ADefaultPawn>(Fixture.World->GetPlayerPawn());
	REQUIRE(Pawn != nullptr);
	CHECK(Pawn->FindComponent<FCameraComponent>());
	CHECK(Fixture.Scene.GetActiveCamera() == Pawn->GetEntity());
	CHECK(Fixture.World->GetPlayerInput().HasAxis("DefaultPawn_MoveForward"));

	// W for half a second at 8 m/s, forward being -Z.
	Fixture.Input.SetKey(EKey::W, true);
	for (int Frame = 0; Frame < 5; ++Frame)
	{
		Fixture.Tick(0.1);
	}
	CheckNear(Pawn->GetActorLocation(), FVector(0.0f, 0.0f, -4.0f));
	// Two keys at once are no faster than one.
	Fixture.Input.SetKey(EKey::E, true);
	Fixture.Tick(0.1);
	CHECK(glm::distance(Pawn->GetActorLocation(), FVector(0.0f, 0.0f, -4.0f)) == doctest::Approx(0.8f));
}

TEST_CASE("The default pawn flies with a gamepad too, and turns as fast at any frame rate")
{
	const auto Fly = [](int32 NumFrames)
	{
		FWorldFixture Fixture;
		Fixture.Desc.GameMode = "GameModeBase";
		Fixture.Start();
		Fixture.Tick();
		APlayerController* Player = Fixture.World->GetFirstPlayerController();
		REQUIRE(Player != nullptr);
		CHECK_FALSE(Player->IsGamepadConnected());
		CHECK_FALSE(Player->IsUsingGamepad());

		// Half a second to the right and up, with the stick half way to the side.
		Fixture.Input.SetGamepadAxis(EGamepadAxis::RightX, 0.5f);
		Fixture.Input.SetGamepadAxis(EGamepadAxis::RightY, 1.0f);
		CHECK(Player->IsGamepadConnected());
		CHECK(Player->IsUsingGamepad());
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			Fixture.Tick(0.5 / NumFrames);
		}
		const FRotator Turned = Player->GetControlRotation();
		CHECK(Turned.Yaw == doctest::Approx(-30.0f));
		CHECK(Turned.Pitch == doctest::Approx(45.0f));

		// Then at half speed to the left, and up.
		Player->SetControlRotation(FRotator());
		Fixture.Input.SetGamepadAxis(EGamepadAxis::RightX, 0.0f);
		Fixture.Input.SetGamepadAxis(EGamepadAxis::RightY, 0.0f);
		Fixture.Input.SetGamepadAxis(EGamepadAxis::LeftX, -0.5f);
		Fixture.Tick(0.5);
		CheckNear(Fixture.World->GetPlayerPawn()->GetActorLocation(), FVector(-2.0f, 0.0f, 0.0f));
		Fixture.Input.SetGamepadAxis(EGamepadAxis::LeftX, 0.0f);
		Fixture.Input.SetGamepadButton(EGamepadButton::FaceBottom, true);
		Fixture.Tick(0.5);
		CheckNear(Fixture.World->GetPlayerPawn()->GetActorLocation(), FVector(-2.0f, 4.0f, 0.0f));
	};
	Fly(5);
	Fly(60);
}

TEST_CASE("A pawn without a player turns nothing at any rate")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Pawn", {{"TestPawn", {}}});
	Fixture.Start();
	Fixture.Tick();
	APawn* Pawn = Cast<APawn>(Fixture.World->GetActor(Entity));
	REQUIRE(Pawn != nullptr);
	const FRotator Before = Pawn->GetControlRotation();
	Pawn->AddControllerYawRate(100.0f);
	Pawn->AddControllerPitchRate(100.0f);
	Fixture.Tick();
	CHECK(Pawn->GetControlRotation().Yaw == Before.Yaw);
	CHECK(Pawn->GetControlRotation().Pitch == Before.Pitch);
}

TEST_CASE("The project's mappings come before the default pawn's, and keys that do not exist are said")
{
	FWorldFixture Fixture;
	Fixture.Desc.GameMode = "GameModeBase";
	Fixture.Desc.PlayerInput.Axes = {{"DefaultPawn_MoveForward", "I", 1.0f}, {"Turn", "Nokey", 1.0f}};
	FScopedLogCapture Log;
	Fixture.Start();
	CHECK(Log.Count("The input Turn has a key called 'Nokey', and there is none") == 1);
	Fixture.Tick();
	APawn* Pawn = Fixture.World->GetPlayerPawn();
	REQUIRE(Pawn != nullptr);
	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Tick(0.5);
	CheckNear(Pawn->GetActorLocation(), FVector(0.0f));
	Fixture.Input.SetKey(EKey::I, true);
	Fixture.Tick(0.5);
	CheckNear(Pawn->GetActorLocation(), FVector(0.0f, 0.0f, -4.0f));
}

TEST_CASE("Characters walk with their movement input and jump from the ground")
{
	FGameFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Hero", {{"TestCharacter", {{"AutoPossessPlayer", true}}}});
	Fixture.Start();
	Fixture.Tick();
	ATestCharacter* Character = Cast<ATestCharacter>(Fixture.World->GetActor(Entity));
	REQUIRE(Character != nullptr);
	REQUIRE(Fixture.World->GetPlayerPawn() == Character);
	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	REQUIRE(Movement != nullptr);

	// It gets what physics needs to move it: a capsule standing on the entity's origin.
	REQUIRE(Character->FindComponent<FCharacterComponent>());
	const FColliderComponent* Collider = Character->FindComponent<FColliderComponent>().Get();
	REQUIRE(Collider != nullptr);
	CHECK(Collider->Shape == EColliderShape::Capsule);
	CHECK(Collider->Offset.y == doctest::Approx(0.9f));

	Fixture.Input.SetKey(EKey::W, true);
	Fixture.Tick();
	const TComponentRef<FCharacterComponent> Body = Character->FindComponent<FCharacterComponent>();
	CheckNear(Body->Move, FVector(0.0f, 0.0f, -Movement->MaxWalkSpeed));
	CHECK(Movement->IsFalling());

	// Jumping needs the ground under it.
	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	CHECK(Body->Velocity.y == 0.0f);
	CHECK_FALSE(Character->CanJump());
	Body->bOnGround = true;
	CHECK(Character->CanJump());
	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::Space, false);
	Fixture.Tick();
	Fixture.Input.BeginFrame();
	Fixture.Input.SetKey(EKey::Space, true);
	Fixture.Tick();
	CHECK(Body->Velocity.y == doctest::Approx(Movement->JumpZVelocity));
	CHECK(Movement->GetVelocity().y == doctest::Approx(Movement->JumpZVelocity));
	CHECK_FALSE(Character->bPressedJump);

	// Movement input leaves the ground's plane only when it flies.
	Fixture.Input.SetKey(EKey::W, false);
	Character->AddMovementInput(FVector(0.0f, 1.0f, 0.0f));
	Fixture.Tick();
	CheckNear(Body->Move, FVector(0.0f));
	Body->GravityScale = 0.0f;
	Character->AddMovementInput(FVector(0.0f, 3.0f, 0.0f));
	Fixture.Tick();
	CheckNear(Body->Move, FVector(0.0f, Movement->MaxWalkSpeed, 0.0f));
}

TEST_CASE("Characters can turn to face where they walk, no faster than their rotation rate")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Walker", {{"Character", {}}});
	Fixture.Start();
	Fixture.Tick();
	ACharacter* Character = Cast<ACharacter>(Fixture.World->GetActor(Entity));
	REQUIRE(Character != nullptr);
	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	Movement->bOrientRotationToMovement = true;
	Movement->RotationRate = 450.0f;
	// To the right (+X) is a yaw of -90 degrees.
	Character->AddMovementInput(FVector(1.0f, 0.0f, 0.0f));
	Fixture.Tick(0.1);
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-45.0f));
	Character->AddMovementInput(FVector(1.0f, 0.0f, 0.0f));
	Fixture.Tick(0.1);
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-90.0f));
	Character->AddMovementInput(FVector(1.0f, 0.0f, 0.0f));
	Fixture.Tick(0.1);
	CHECK(Character->GetActorRotation().Yaw == doctest::Approx(-90.0f));
}
