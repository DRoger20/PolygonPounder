---
name: polygon-gameplay
description: How to write a game's behaviour as C++ classes or Blueprints in Polygon Pounder (actors and components like Unreal's, UPROPERTYs, compiling and reloading in the editor, graphs of nodes), and how to extend the gameplay framework in Engine/Source/Gameplay.
---

# C++ gameplay

Read the "C++ gameplay" section of `AGENTS.md` first. A game's code is classes like Unreal's, in the project's
`Source` folder, compiled into a module that the editor and the exported game load.

## Writing a class

Start from the editor (Tools > New C++ Class..., or the agent API's `CreateClass { "Name": "Door", "Parent": "Actor" }`),
which writes the header and the source file, then fill them in:

```cpp
#pragma once

#include "Gameplay/Actor.h"

#include "Door.generated.h"   // always the last include

/** Swings open when something comes into its trigger. The editor shows this comment. */
UCLASS()
class ADoor : public AActor
{
	GENERATED_BODY()

public:
	void BeginPlay() override;
	void Tick(float DeltaSeconds) override;
	void NotifyActorBeginOverlap(AActor* Other) override;

	/** Degrees it opens by. */
	UPROPERTY(EditAnywhere)
	float OpenAngle = 90.0f;

	/** Read live by tools while the game plays. */
	UPROPERTY(VisibleAnywhere)
	bool bOpen = false;

	/** Becomes null when the actor goes. */
	UPROPERTY()
	AActor* Opener = nullptr;
};
```

- Actors (`A`) are an entity's behaviour: one per entity, the first class of its Actor component that derives from
  `AActor`. Components (`U`, deriving from `UActorComponent`) are reusable parts: as many as the entity lists, plus the
  ones its actor makes in its constructor with `CreateDefaultSubobject<UHealth>("Health")`.
- `UCLASS(Abstract)` is a base for others only. The editor offers every other actor class in its Place Actors panel
  (All Classes) and for Actor components, except `UCLASS(NotPlaceable)` ones and their subclasses: classes the game
  makes itself, as the game mode and the controllers are. A subclass says `UCLASS(Placeable)` to be offered again.
- Constructors only set members and make components: there is no entity, world or position yet. Do the rest in
  `BeginPlay`, when every object of the scene exists and has its saved values.
- Override `Tick` (every frame; `PrimaryActorTick` can slow it down or turn it off), `FixedTick` (with physics, for
  forces), `EndPlay`, `NotifyHit`/`NotifyEndHit` (colliders that touch), `NotifyActorBeginOverlap`/`EndOverlap`
  (triggers) and `NotifyJointBroken`. `NotifyImpact(const FImpact&)` in place of `NotifyHit` says where, how fast and how
  hard, and with which collider: for sounds, sparks and damage from a fall. Components have `TickComponent` and the same events through their owner.
- Move and look with `GetActorLocation`, `SetActorLocation`, `AddActorWorldRotation(FRotator(Pitch, Yaw, Roll))`,
  `GetActorForwardVector` (-Z) and the like; units are metres, +Y is up. The scene's data components (Transform,
  MeshRenderer, RigidBody, Character, AudioSource...) are reached with `FindComponent<FRigidBodyComponent>()`, which
  returns a `TComponentRef` that stays valid; `AddComponent<T>()` and `RemoveComponent<T>()` change them.
- Lights are such components too (Place Actors > Lights): a torch that flickers sets `Intensity` of
  `FindComponent<FPointLightComponent>()` in `Tick`, a switch sets it to 0, and a flash is a prefab with a PointLight that
  is spawned with a short `SetLifeSpan`.
- `GetWorld()->GetLandscapeHeight(Location)` is the height of a landscape's ground above or below a place, or nothing
  beside it, to put something onto it (it takes a `std::optional<float>`). Characters and traces meet the ground by
  themselves.
- Effects (fire, smoke, sparks, an explosion) are entities with a ParticleSystem component, from Place Actors > Visual
  Effects. One that happens now and then, such as an explosion or a hit, is a prefab: place it, set it up, save it (Save
  as Prefab... in its menu in the Outliner), and `GetWorld()->SpawnPrefab("Effects/Explosion.prefab.json", Location)`
  plays it once; `DestroyWhenFinished` on its first entity takes it away afterwards. One that belongs to something, such
  as an engine's flame, is a child entity with `Playing` off:
  `FindComponentInChildren<FParticleSystemComponent>()->Play()` begins it (anew, with its burst) and `Stop()` lets its
  last particles live on. Everything else can be changed while it plays, such as `SpawnRate` with the speed of a car. C#
  has the same `Play` and `Stop` on `ParticleSystem`.
- Enemies, pickups and whatever else a level has many of are prefabs: save one (Save as Prefab... in its menu), and drag
  the file from the Content Browser into the scene for each. Changing the prefab (Open in the Details panel of an
  instance, or Apply after changing one) changes them all, but for what an instance has changed itself, in blue.
  `SpawnPrefab` makes the same entities while the game plays.
- Trails: a Trail component on an entity below a sword (its Y axis along the blade, `Facing` Entity, `Width` its length)
  or a rocket. Set `bEmitting` (C#: `Emitting`) while the sword swings. Before a teleport call `Clear()`, or set it to
  false for a frame, or the ribbon goes all the way. A rocket that hits something detaches its trail's entity, sets
  `bEmitting` to false, and with `DestroyWhenFinished` the entity goes once the ribbon has faded.
- The world: `GetWorld()->SpawnActor<ABullet>(Location)`, `SpawnPrefab("Prefabs/Enemy.prefab.json", Location)`,
  `FindActor("Player")`, `GetAllActorsOfClass<AEnemy>()`, `LineTraceSingle`, `SphereOverlapActors`,
  `PlaySoundAtLocation(LoadAsset<FSoundAsset>("Sounds/Hit.wav"), Location)` (both take an `ESoundGroup`),
  `SetSoundGroupVolume(ESoundGroup::Music, 0.5f)` for an options menu, `GetInput()` (keys as C#'s `Key` names in
  `Platform/Input.h`), `GetTimeSeconds()`, `QuitGame()`. `Destroy()` ends an actor and its children; `Cast<T>` and
  `IsValid` work as in Unreal.
- The user interface (score, menus) is entities too: a Widget component for the place on the screen with a TextBlock or an
  Image in it, made in the editor (Place Actors > User Interface). Code changes them like any component:
  `GetWorld()->FindActor("Score")->FindComponent<FTextBlockComponent>()->Text = "Score: " + std::to_string(Score);`, and
  `FindComponent<FWidgetComponent>()->bVisible = false` hides a widget with everything below it. Find the actor once, in
  `BeginPlay`, and keep it in a `UPROPERTY()` pointer.
- Health and loading bars (Place Actors > User Interface > Progress Bar) have a ProgressBar component:
  `HealthBar->FindComponent<FProgressBarComponent>()->Percent = Health / MaxHealth;`, from 0 to 1. `BarFillType` is the
  way it fills; the empty part is the entity's Image, and a TextBlock on it is drawn over both.
- A name or a health bar over a character (Place Actors > User Interface > Name Tag) is a widget whose `Space` is
  `World`: it hangs from its entity's place in the world, so drag it onto the character in the Outliner and it follows.
  The widgets below it are laid out in it. Walls hide it unless `bHideBehindObjects` is off, and `MaxDrawDistance`
  hides it from afar. From the character's class: `for (AActor* Child : GetAttachedActors())`, and the one whose
  `FindComponent<FTextBlockComponent>()` is there is the name.
- Buttons (Place Actors > User Interface > Button) are widgets with a Button component. Bind their actor's events in
  `BeginPlay`, as a `UButton`'s: `GetWorld()->FindActor("Play")->OnClicked.AddDynamic(this, &AMenu::StartGame);`, and
  `OnPressed`, `OnReleased`, `OnHovered` and `OnUnhovered` alike. `AddWeakLambda(this, [this]() { ... })` takes any
  function, such as one that knows which button it is for. A click on a button is not in `GetInput()` nor in the pawn's
  bindings. Setting the Button component's `bEnabled` to false greys it out.
- For a gamepad and the arrow keys, tick `DefaultFocus` on the button of each menu where choosing begins. While that one
  is on the screen, the directional pad, the left stick and the arrow keys go from button to button, the bottom face
  button, Enter and Space press the chosen one, with the same events as the mouse, and the game's code has none of these
  keys. Leave it off for buttons that are on the screen while the game is played.
- Events of your own: a member `TMulticastDelegate<int32> OnScoreChanged;`, others `AddDynamic` to it, and
  `OnScoreChanged.Broadcast(Score)` calls them. Bindings end with the object they were added for.
- Levels: `GetWorld()->OpenLevel("Scenes/Level2.scene.json")` plays another scene from the next frame on and
  `RestartLevel()` this one from its start; `GetCurrentLevelPath()` says which one plays. Everything in the old level
  ends (`EndPlay(EEndPlayReason::LevelTransition)`), so what has to last (the score, what the player carries) belongs
  in a game instance: `CreateClass { "Name": "MyGameInstance", "Parent": "GameInstance" }`, `"GameInstance":
  "MyGameInstance"` in `Project.json` (people choose it in Edit > Project Settings...), and
  `GetGameInstance<UMyGameInstance>()` from any actor or component. Its `Init` runs when the game starts and
  `Shutdown` when it ends.
- Large levels: `"LoadingScene": "Scenes/Loading.scene.json"` in `Project.json` names what plays while the game opens
  another level, such as a picture and a progress bar with `"ShowsLoading": true`; it needs no code, and
  `GetWorld()->GetLoadingProgress()` is there for those that want some. `GetWorld()->PreloadLevel("Scenes/Level2.scene.json")`
  reads a level while this one plays, for instance at the door to it, and then `OpenLevel` has nothing to wait for
  (`GetPreloadProgress`); it works for prefabs that are spawned later too. Cut a world that is too large to be there as a
  whole into scenes, and put an entity with a LevelStreaming component at the place of each: it is there while the camera
  is within `LoadDistance`, or while the game sets `bShouldBeLoaded`. What is in it is relative to that entity.
- Fog (Place Actors > Lights > Fog) hides where the world ends, and MeshRenderers of small things take a `MaxDrawDistance`.
- Saving: derive a class from `USaveGame` (`CreateClass` with the parent `SaveGame`) with a `UPROPERTY()` for
  everything to save, lists too (`TArray<FString>`), then `TUniquePtr<UProgress> Progress =
  CreateSaveGameObject<UProgress>();`, fill it in, and `GetWorld()->SaveGameToSlot(*Progress, "Slot 1")`.
  `GetWorld()->LoadGameFromSlot<UProgress>("Slot 1")` gives it back, or null if there is none; `DoesSaveGameExist`
  (for a Continue button), `DeleteGameInSlot` and `GetSaveGameSlots` do what they say. Save names rather than entities
  and pointers, which are others the next time. The files are in the user's folder for such things, and in the
  project's `Saved/SaveGames` while playing in the editor.
- Properties: only `ObjectMacros.h`'s types (bool, int32, uint32, float, FVector2D, FVector, FVector4, FQuat,
  FRotator, FString, FEntity, asset handles, actor and component pointers, TSubclassOf, and in a plain `UPROPERTY()` a
  TArray of these). Another type is a compile error on the member's line. Renaming a property loses the
  values scenes saved for it (a warning names them).

## The player: game mode, controller, pawn

The game framework is Unreal's. Name a game mode in `Project.json` (`"GameMode": "ShooterGameMode"`, or the engine's
`"GameModeBase"`), and the world makes it, the player's controller and the player's pawn when the game starts:

```cpp
UCLASS()
class AShooterGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AShooterGameMode() { DefaultPawnClass = AHero::StaticClass(); }
};

UCLASS()
class AHero : public ACharacter
{
	GENERATED_BODY()

public:
	void SetupPlayerInputComponent(UInputComponent* Input) override
	{
		Super::SetupPlayerInputComponent(Input);
		Input->BindAxis("MoveForward", this, &AHero::MoveForward);
		Input->BindAxis("Turn", this, &APawn::AddControllerYawInput);
		Input->BindAxis("LookUp", this, &APawn::AddControllerPitchInput);
		Input->BindAxis("TurnRate", this, &APawn::AddControllerYawRate);
		Input->BindAxis("LookUpRate", this, &APawn::AddControllerPitchRate);
		Input->BindAction("Jump", IE_Pressed, this, &ACharacter::Jump);
	}

	void MoveForward(float Value) { AddMovementInput(GetActorForwardVector(), Value); }
};
```

- The names bound are `Project.json`'s `Input` mappings (for people, the Input page of Edit > Project Settings...),
  which the C++ template writes (MoveForward, MoveRight, Turn, LookUp, TurnRate, LookUpRate, Jump): `"Axes": [ {
  "Name": "Turn", "Key": "MouseX", "Scale": 0.2 } ]`, `"Actions": [ { "Name": "Jump", "Key": "Space" } ]`. Keys are
  `Platform/Input.h`'s names, `LeftMouseButton` and its sisters, `MouseX`, `MouseY` (up is positive) and
  `MouseWheelAxis`, or `None` for a key still to be chosen; a name the engine does not know is a warning when the game
  starts. `BindKey(EKey::Escape, IE_Pressed, ...)` binds a key directly.
- Gamepads have Unreal's names (`FKey::FromName` lists them): `Gamepad_FaceButton_Bottom` (A or cross) and its sisters,
  `Gamepad_LeftShoulder`, `Gamepad_RightTrigger`, `Gamepad_DPad_Up`, `Gamepad_Special_Right` (Menu or Options), and the
  axes `Gamepad_LeftX`, `Gamepad_LeftY` (up is positive), `Gamepad_RightX`, `Gamepad_RightY`, `Gamepad_RightTriggerAxis`.
  Moving takes a stick as it takes W: `{ "Name": "MoveForward", "Key": "Gamepad_LeftY" }`. Turning does not take it as it
  takes the mouse, whose value is how far it moved in the frame: map it to an axis of its own with degrees per second as
  the scale, `{ "Name": "TurnRate", "Key": "Gamepad_RightX", "Scale": 150 }`, and bind `AddControllerYawRate`, or
  multiply with `GetWorld()->GetDeltaSeconds()`. Projects made before have none of these mappings: add them. The player
  controller's `IsUsingGamepad` says which buttons to tell the player of.
- The pawn the player gets: a pawn of the scene with `AutoPossessPlayer` ticked, else a new `DefaultPawnClass` at the
  first entity with the `PlayerStart` class. The player looks through the first camera at or below the pawn, which turns
  with the controller (put a camera entity below a character as its head); `ADefaultPawn` is its own camera. The C++
  template's game mode (`<Name>GameModeBase`) is where to name a pawn class of the game's own.
- Third person: an entity below the pawn at the point to look at (the camera boom) with a `SpringArmComponent`
  (`TargetArmLength`, `bUsePawnControlRotation`, `SocketOffset`, `bDoCollisionTest`, `bEnableCameraLag`), and the camera's
  entity below that. The arm turns the boom and puts the camera behind it, nearer when something is in between; the
  camera turns with the arm, not with the controller.
- The game has the mouse while it plays (hidden, held in the window), and buttons need the cursor: to open a menu,
  show its widget (`bVisible`), set `bShowMouseCursor` on the player's controller and call the pawn's
  `DisableInput(Controller)`; to close it, the reverse with `EnableInput`. The controller's own bindings
  (`SetupInputComponent`) go on meanwhile, so bind the menu's key there. A menu that is a scene of its own needs no
  camera and no player: give it World Settings (Place Actors > Basic) whose `GameMode` is `None`, in place of the
  project's, and it never captures the mouse. In the editor Shift+F1 frees the mouse and a click in the viewport gives
  it back.
- A pause menu: in the controller's `SetupInputComponent`, `GetInputComponent()->BindKey(EKey::Escape, IE_Pressed, this,
  &AHeroController::TogglePause).bExecuteWhenPaused = true;`, and `TogglePause` calls
  `GetWorld()->SetGamePaused(!GetWorld()->IsPaused())`, shows the menu's widget and sets `bShowMouseCursor` (no
  `DisableInput` is needed). From the next frame on physics, ticks, timers, `GetTimeSeconds` and sounds in the world
  wait. Buttons' events go on, and so do bindings with `bExecuteWhenPaused`, ticks with
  `PrimaryActorTick.bTickEvenWhenPaused` (or a component's), `PlaySound2D` and audio sources with `PlayWhenPaused` (the
  menu's music); `GetUnpausedTimeSeconds` is the clock for a menu that moves.
- `ACharacter` walks with the engine's character physics: its `CharacterMovement` component adds a Character component
  and a capsule (origin at the feet) if the entity has none, and sets `MaxWalkSpeed`, `JumpZVelocity` and
  `bOrientRotationToMovement`. A plain `APawn` collects movement input (`ConsumeMovementInputVector`) for code of yours
  to use.
- Animated characters: put a model with a skin below the character's entity (the Content Browser's .fbx dragged onto
  it; its root has an AnimationPlayer) and add a `CharacterAnimationComponent` to the character's Actor component. Set its
  `Idle`, `Walk`, `Run`, `Jump` and `Fall` to animations (`Models/Hero.fbx#Walk`, or another file's that has bones of the
  same names), and `WalkSpeed` and `RunSpeed` to the speeds they were made for. Characters face -Z: turn a model that
  faces +Z by a yaw of 180. `FindComponentByClass<UCharacterAnimationComponent>()->PlayAnimation(Attack)` plays one once
  over that. Without it, play animations yourself: `FindComponentInChildren<FAnimationPlayerComponent>()->Play(Open.Id,
  false)`, with `UPROPERTY(EditAnywhere) FAnimationAsset Open;`, and `bFinished` says when it is over.
- Reloading while running: `PlayAnimation(Reload, 1.0f, "Spine")` moves only that bone and those after it. Other models
  get an AnimationLayer component, with its `Bone`, and `FAnimationLayerComponent::Play`.
- Footsteps: set events on the walk in the editor's Animation panel, and override `NotifyAnimationEvent(const FString&
  Event, AActor* Model)` of the character or of a component of its, where `Event == "Footstep"`.
- A sword in a hand is an entity below the model with a BoneAttachment component that names the bone; its Transform is
  then relative to the bone. With a kinematic RigidBody and a trigger Collider it hears what it hits.
- Timers: `GetWorld()->GetTimerManager().SetTimer(Handle, this, &AHero::Reload, 2.0f)` calls a function in game time
  (looping too), `SetLifeSpan(3.0f)` destroys an actor after a while, and `FMath` has Unreal's helpers (`Clamp`,
  `FInterpTo`, `RandRange`, `UnwindDegrees`...).
- Enemies and others that walk by themselves: put a Nav Mesh Bounds Volume (Place Actors > Volumes) around the ground
  they may walk on (P shows the nav mesh in the viewport), `CreateClass { "Name": "GuardController", "Parent":
  "AIController" }`, and name it as the `AIControllerClass` of the character, in its Actor component or in its
  constructor (`AIControllerClass = AGuardController::StaticClass();`). In the controller, `OnPossess(APawn*)` is where to
  begin and `OnMoveCompleted(EPathFollowingResult)` where to go on:

  ```cpp
  void AGuardController::OnPossess(APawn* InPawn)
  {
      Super::OnPossess(InPawn);
      MoveToLocation(FVector(10.0f, 0.0f, -4.0f));
  }
  ```

  `MoveToActor(GetWorld()->GetPlayerPawn())` follows someone until they touch, `StopMovement()` gives up, and
  `SetFocus(Actor)` looks at someone while walking. `Blocked` is the result when the way ends before the goal or something
  is in the way: wait a moment (a timer) before the next try. Seeing is a `LineTraceSingle` from eye to eye. A place to
  wander to is `GetWorld()->GetNavigationSystem()->GetRandomReachablePointInRadius(Origin, 10.0f, Point)`; it is null in
  a build without navigation. Characters walk around each other. The nav mesh follows doors and walls that code moves;
  a static collider they may walk through or over regardless has `AffectsNavigation` off.
- `GetWorld()->GetAuthGameMode()`, `GetFirstPlayerController()` and `GetPlayerPawn()` find them from anywhere.

## Blueprints

A class can be a graph of nodes instead: a `.blueprint` file (the Content Browser's menu > New Blueprint, or the agent
API's `SaveBlueprint`, see `polygon-editor-agent`), which needs no compiling. Its class has the file's name and is used
like a C++ one: in an entity's Actor component, as `GameMode` or `GameInstance` in Project.json, in `SpawnActor`. Good
ways to share the work:

- All in Blueprints, for a small game or a first try: `Parent` is `Actor`, `Pawn`, `Character`, `ActorComponent`,
  `GameModeBase` or the like. Variables with `Editable` are in the Details panel, as `UPROPERTY(EditAnywhere)` ones.
- What is much work for the computer or hard to draw in C++, and the rest in Blueprints that derive from it. Mark what
  they may use:

```cpp
/** Takes health away. The comment is the node's tooltip. */
UFUNCTION(BlueprintCallable, Category = "Health")
void Hurt(float Amount = 10.0f);

UFUNCTION(BlueprintPure)
float GetHealthShare() const;

/** Only declare it: calling it runs the Blueprint's event of that name, if it has one. */
UFUNCTION(BlueprintImplementableEvent)
void OnHurt(float Amount, AActor* By);

UPROPERTY(EditAnywhere, BlueprintReadWrite)
float Health = 100.0f;
```

  Parameters and results are bool, int32, float, FString, FVector, FVector2D, FRotator, colours, assets, actors and
  classes; lists only as properties.
- A Blueprint's event takes the place of its parent Blueprint's (Call Parent runs that one too), but not of a C++ class's:
  C++ runs first.

## Compiling and trying it

- In the editor: Compile (Ctrl+B or the toolbar's button). Errors appear in the log with file and line; the code that
  ran before stays loaded. Code compiled while playing is loaded when play stops.
- Give an entity the class in the inspector (Actor component, Add Class) or through the agent API:
  `"Actor": { "Classes": [ { "Class": "Door", "Fields": { "OpenAngle": { "Type": "Float", "Value": 120 } } } ] }`.
  `DescribeClass` lists a class's fields in that format, and while playing `GetEntity`'s `RunningClasses` shows the
  live values.
- Outside the editor: `cmake -S <project> -B <project>/Intermediate/Manual -DPP_ENGINE=<build>/Engine/PolygonPounder.cmake`
  and `cmake --build`; the module ends up in `Binaries/`.

## Extending the framework (engine code)

- Engine classes live in `Engine/Source/Gameplay` and use the same macros; the header tool reads that folder at build
  time (`PP_GenerateClasses` in `Engine/CMakeLists.txt`). A new class there needs nothing else to be found by name.
- Keep game modules in mind: engine code is compiled into every module too, so anything a process must have only one
  of (a registry, a cache, a counter) goes through `FGameModuleHost` from the program, and classes are compared through
  `UClass` (by name), never by address, `typeid` or `dynamic_cast`. A change to shared headers changes the engine
  build id, so old modules are refused until they are compiled again.
- Nothing made by a module may outlive it: objects end with their world, and component pools of types only the module
  knows are removed by `FGameplayHost` before it unloads.
- Engine code runs in game modules too, so a module must export only its entry points (`PP_AddGameModule` sees to it):
  on macOS, exported weak symbols are shared with the program, and the module is then never unloaded.
- Tests: classes for tests are in `Tests/Gameplay/Classes` (read by the header tool like a game's), worlds are made with
  `Tests/Gameplay/WorldFixture.h` (`TestGameFramework.cpp` plays the framework with a test game mode and pawn), and
  module behaviour (loading, replacing, refusing) uses the two versions in
  `Tests/GameModules`. `Tests/Scripting/Editor/TestCppGame.cpp` compiles a real project end to end: extend it when the
  editor's handling of C++ code changes.
