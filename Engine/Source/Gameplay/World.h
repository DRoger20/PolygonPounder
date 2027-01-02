#pragma once

#include "Core/PhysicsTypes.h"
#include "Core/Project.h"
#include "Core/Scene.h"
#include "Gameplay/Actor.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"
#include "Gameplay/PlayerInput.h"
#include "Gameplay/SaveGame.h"
#include "Gameplay/TimerManager.h"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AAIController;
class AGameModeBase;
class APawn;
class APlayerController;
class FClassRegistry;
class FInputState;
class FSaveGameStore;
class FWidgetInput;
class IAssetResolver;
enum class EButtonEvent : uint8;
class IAudioEngine;
class FLandscapeLibrary;
class INavigationSystem;

/** What a world works with. Everything must outlive it. */
struct FWorldDesc
{
	/** The classes entities and SpawnActor can use. */
	const FClassRegistry* Classes = nullptr;
	/** Optional: without it, traces hit nothing and nothing touches. */
	IPhysicsWorld* Physics = nullptr;
	/** Finds the ways of AI controllers' pawns. Optional: without it, they only go straight. */
	INavigationSystem* Navigation = nullptr;
	/** The ground that GetLandscapeHeight looks at. Optional: without it, there is none. */
	const FLandscapeLibrary* Landscapes = nullptr;
	/** Optional: without it, the game is silent. */
	IAudioEngine* Audio = nullptr;
	/** The keyboard and mouse. Optional: without it, nothing is pressed. */
	const FInputState* Input = nullptr;
	/** What the mouse does to the buttons of the user interface. Optional: without it, nothing. */
	const FWidgetInput* WidgetInput = nullptr;
	/** Loads an asset of the project: its id, or InvalidAssetId after logging why. Optional. */
	std::function<uint32(EAssetType Type, std::string_view Path)> LoadAsset;
	/**
	 * Adds the entities of a prefab, scene or model file of the project to the world's scene, and returns them, a root
	 * first; none, after logging why, if it cannot. Optional.
	 */
	std::function<std::vector<FEntity>(std::string_view Path)> Instantiate;
	/** Finds the paths of assets, and assets by their paths, for saved games. Optional: without it, they are lost. */
	IAssetResolver* Assets = nullptr;
	/** Where the game's progress is saved. Optional: without it, nothing can be saved. */
	const FSaveGameStore* SaveGames = nullptr;
	/** What lasts longer than the world. Optional: whoever runs the world makes it, and frees it after the world. */
	UGameInstance* GameInstance = nullptr;
	/** What QuitGame does. Optional. */
	std::function<void()> Quit;
	/** The scene's path in the project, or empty if it was never saved. */
	std::string LevelPath;
	/** What OpenLevel and RestartLevel do; false, after logging why, if they cannot. Optional, both or neither. */
	std::function<bool(std::string_view Path)> OpenLevel;
	std::function<bool()> RestartLevel;
	/** What PreloadLevel, GetPreloadProgress and GetLoadingProgress do. Optional, all or none. */
	std::function<bool(std::string_view Path)> PreloadLevel;
	std::function<float(std::string_view Path)> GetPreloadProgress;
	std::function<float()> GetLoadingProgress;
	/** Whether the world ends for another level's to begin, rather than with the game. Optional. */
	std::function<bool()> IsChangingLevel;
	/** What SetGamePaused does, and whether the game is paused now. Optional, both or neither. */
	std::function<void(bool bPaused)> SetPaused;
	std::function<bool()> IsPaused;
	/**
	 * Captures the mouse for the game or lets it go (FEngineLoop::SetWantsMouseCapture): called every frame, after the
	 * input is processed, with whether the player's controller wants it, as its bShowMouseCursor says. Without a player
	 * controller nobody wants it. Optional.
	 */
	std::function<void(bool bCaptured)> CaptureMouse;
	/**
	 * The class of the game's rules (an AGameModeBase, named without its prefix), which the world makes when the game
	 * starts, with the player's controller and pawn. Optional: without it, nothing is made for the player. The scene
	 * can name another (FWorldSettingsComponent).
	 */
	std::string GameMode;
	/** The project's input mappings, which the player's input components bind to. */
	FProjectInput PlayerInput;
};

/** What a trace hit. */
struct FHitResult
{
	AActor* Actor = nullptr;
	FVector Location{0.0f};
	/** Points away from the surface. */
	FVector Normal{0.0f, 1.0f, 0.0f};
	/** Metres from the trace's start. */
	float Distance = 0.0f;
	/** The actor whose collider it is: Actor, or one below it whose collider is a part of its body. */
	AActor* Collider = nullptr;

	AActor* GetActor() const { return Actor; }
};

/**
 * A scene that plays, as C++ gameplay code sees it. It makes the actors and components the entities' Actor components
 * (FActorClassComponent) name, runs them, and gives them what they need of the engine.
 *
 * It follows the scene: entities that appear, go, or get other classes while it plays are noticed at the next update,
 * whoever changed them. Everything happens on the game thread.
 */
class UWorld
{
public:
	UWorld(FScene& InScene, FWorldDesc InDesc);
	/**
	 * Ends play for everything that is left, with EEndPlayReason::LevelTransition if another level follows; else with
	 * Quit, and then shuts the game instance down.
	 */
	~UWorld();

	UWorld(const UWorld&) = delete;
	UWorld& operator=(const UWorld&) = delete;

	// ---- Actors ----

	/**
	 * Makes an actor with an entity of its own at a place in the world. It has begun to play when this returns. Null,
	 * after logging why, for no class, an abstract one or one that is no actor, and while the world ends.
	 */
	AActor* SpawnActor(const UClass* Class,
					   const FVector& Location = FVector(0.0f),
					   const FQuat& Rotation = FQuat(1.0f, 0.0f, 0.0f, 0.0f));

	template <typename T>
	T* SpawnActor(const FVector& Location = FVector(0.0f), const FQuat& Rotation = FQuat(1.0f, 0.0f, 0.0f, 0.0f))
	{
		return static_cast<T*>(SpawnActor(T::StaticClass(), Location, Rotation));
	}

	/** Spawns a class that is a T or derives from it, such as one chosen in the editor. */
	template <typename T>
	T* SpawnActor(TSubclassOf<T> Class,
				  const FVector& Location = FVector(0.0f),
				  const FQuat& Rotation = FQuat(1.0f, 0.0f, 0.0f, 0.0f))
	{
		return static_cast<T*>(SpawnActor(Class.Get(), Location, Rotation));
	}

	/**
	 * Adds the entities of a prefab, scene or model file of the project ("Prefabs/Enemy.prefab.json"), and returns the
	 * actor of the first, moved to a place in the world. Null, after logging why, if it cannot be loaded.
	 */
	AActor*
	SpawnPrefab(std::string_view Path, const FVector& Location, const FQuat& Rotation = FQuat(1.0f, 0.0f, 0.0f, 0.0f));

	/** The actor of an entity: its class's, or a plain one. Null only for an entity that does not exist. */
	AActor* GetActor(FEntity Entity);

	/** The actor of an entity of this name, or null. If names are not unique, which one is unspecified. */
	AActor* FindActor(std::string_view Name);

	/** Every actor that is a T, in the order they were made. Entities without a class are not among them. */
	template <typename T>
	std::vector<T*> GetAllActorsOfClass() const
	{
		std::vector<T*> Found;
		for (AActor* Actor : GetAllActorsOfClass(T::StaticClass()))
		{
			Found.push_back(static_cast<T*>(Actor));
		}
		return Found;
	}
	std::vector<AActor*> GetAllActorsOfClass(const UClass* Class) const;

	// ---- The game ----

	/** Seconds the game has played, without those it was paused. */
	float GetTimeSeconds() const { return static_cast<float>(TimeSeconds); }
	/** Seconds since the game started, those it was paused included. */
	float GetUnpausedTimeSeconds() const { return static_cast<float>(UnpausedTimeSeconds); }
	/** Seconds since the last frame, as Tick gets them. */
	float GetDeltaSeconds() const { return DeltaSeconds; }

	/** The keyboard and mouse. */
	const FInputState& GetInput() const;

	/** The names the game gives keys and mouse movements: the project's input mappings, and those the game adds. */
	FPlayerInput& GetPlayerInput() { return PlayerInput; }
	const FPlayerInput& GetPlayerInput() const { return PlayerInput; }

	/** The game's rules, or null for a game without them (FWorldDesc::GameMode). */
	AGameModeBase* GetAuthGameMode() const { return GameMode; }
	/** The player's controller, or null. */
	APlayerController* GetFirstPlayerController() const;
	/** The pawn the player controls, or null. */
	APawn* GetPlayerPawn() const;

	/** Calls functions later, in game time. */
	FTimerManager& GetTimerManager() { return TimerManager; }
	const FTimerManager& GetTimerManager() const { return TimerManager; }

	/** Ends the game; in the editor, stops playing. */
	void QuitGame();

	/**
	 * Plays another level from the next frame on, a scene of the project such as "Scenes/Level2.scene.json", as
	 * Unreal's OpenLevel: everything in this one ends, with EEndPlayReason::LevelTransition, and only the game instance
	 * stays. The rest of this frame runs as usual. False, after logging why, if there is no such scene. One that turns
	 * out to be unusable is reported when it is loaded, and this one plays on.
	 */
	bool OpenLevel(std::string_view Path);
	/** Plays this level from its start, as after the player lost. */
	bool RestartLevel();

	/**
	 * Begins to read a level or a prefab of the project, with its meshes, textures and sounds, while this one plays on.
	 * OpenLevel, SpawnPrefab and LevelStreaming components then find them there. False, after logging why, if there is
	 * no such file.
	 */
	bool PreloadLevel(std::string_view Path);
	/** How much of a level that PreloadLevel was called for is there, from 0 to 1, and 0 for others. */
	float GetPreloadProgress(std::string_view Path) const;
	/** For the code of a loading scene: how much is there of the level that the game is opening, from 0 to 1. */
	float GetLoadingProgress() const;

	/** The level that plays, as OpenLevel takes it, or empty for a scene that was never saved. */
	const FString& GetCurrentLevelPath() const { return Desc.LevelPath; }

	/** True while the world ends for another level to play, rather than with the game. */
	bool IsChangingLevel() const { return Desc.IsChangingLevel && Desc.IsChangingLevel(); }

	/** What lasts while levels come and go: the game's own class if it is a T, else null. */
	template <typename T = UGameInstance>
	T* GetGameInstance() const
	{
		return Cast<T>(Desc.GameInstance);
	}

	// ---- Saving ----

	/**
	 * Saves the game's progress under a name, a slot, in place of what it had: every UPROPERTY of SaveGame that is not
	 * Transient. Slots are files in the folder the system keeps such things in (FSaveGameStore; in the editor, the
	 * project's Saved folder); their names have letters without accents, digits, spaces, "-" and "_". False, after
	 * logging why, if it cannot be saved.
	 */
	bool SaveGameToSlot(const USaveGame& SaveGame, std::string_view Slot);

	/** What a slot has, or null if it is empty, cannot be read or has another class of save game, which is logged. */
	template <typename T>
	TUniquePtr<T> LoadGameFromSlot(std::string_view Slot)
	{
		return TUniquePtr<T>(static_cast<T*>(LoadGameFromSlot(Slot, T::StaticClass()).release()));
	}
	TUniquePtr<USaveGame> LoadGameFromSlot(std::string_view Slot, const UClass* Class);

	bool DoesSaveGameExist(std::string_view Slot) const;
	/** Empties a slot; false if it was empty. */
	bool DeleteGameInSlot(std::string_view Slot);
	/** The slots that are not empty, sorted by name. */
	TArray<FString> GetSaveGameSlots() const;

	/**
	 * The same for the variables of an object's Blueprint, without those that are actors. Loading gives it those that
	 * it has a variable for, of the same name and type, whoever saved them.
	 */
	bool SaveBlueprintToSlot(const UObject& Object, std::string_view Slot);
	bool LoadBlueprintFromSlot(UObject& Object, std::string_view Slot);

	/**
	 * Pauses the game from the next frame on, or lets it play on, as Unreal's SetGamePaused: physics, ticks, timers,
	 * game time and the sounds in the world wait. What goes on is the user interface with its buttons' events, input
	 * bindings with bExecuteWhenPaused, ticks with bTickEvenWhenPaused and PlaySound2D. False if it cannot be paused.
	 */
	bool SetGamePaused(bool bPaused);
	bool IsPaused() const { return Desc.IsPaused && Desc.IsPaused(); }

	// ---- Physics ----

	/**
	 * The first thing between two points, ignoring triggers and one actor. Only colliders in one of the Layers
	 * (FColliderComponent::Layers) are hit.
	 */
	bool LineTraceSingle(FHitResult& OutHit,
						 const FVector& Start,
						 const FVector& End,
						 const AActor* Ignored = nullptr,
						 uint32 Layers = AllCollisionLayers);

	/** The actors whose colliders, triggers included, overlap a sphere. */
	std::vector<AActor*> SphereOverlapActors(const FVector& Center, float Radius, uint32 Layers = AllCollisionLayers);

	/** The physics world, or null without one. */
	IPhysicsWorld* GetPhysics() const { return Desc.Physics; }

	/**
	 * The height of the ground at a place, above or below it, or nothing where there is no landscape. It needs no
	 * collider, and is much faster than a trace.
	 */
	std::optional<float> GetLandscapeHeight(const FVector& Location) const;

	/** Finds ways over the scene's nav mesh, and places on it (FNavMeshBoundsComponent), or null without one. */
	INavigationSystem* GetNavigationSystem() const { return Desc.Navigation; }

	// ---- Sounds and other assets ----

	/** Plays a sound once, the same wherever the listener is, also while the game is paused; false if it cannot. */
	bool PlaySound2D(FSoundAsset Sound, float Volume = 1.0f, ESoundGroup Group = ESoundGroup::Effects);
	/** Plays a sound once at a place in the world. */
	bool PlaySoundAtLocation(FSoundAsset Sound,
							 const FVector& Location,
							 float Volume = 1.0f,
							 ESoundGroup Group = ESoundGroup::Effects);

	/**
	 * The volumes of an options menu, from 0 to 1 or more: that of one kind of sound (FAudioSourceComponent::Group), as
	 * Unreal's sound classes have, and the master volume of all. They last until the game ends; what the player chose
	 * is kept in a save game. Without an audio engine they do nothing, and are 1.
	 */
	void SetSoundGroupVolume(ESoundGroup Group, float Volume);
	float GetSoundGroupVolume(ESoundGroup Group) const;
	void SetMasterVolume(float Volume);
	float GetMasterVolume() const;

	/** The audio engine, or null without one. */
	IAudioEngine* GetAudio() const { return Desc.Audio; }

	/** Loads an asset of the project, such as LoadAsset<FSoundAsset>("Sounds/Jump.wav"), or finds it if it is loaded.
	 */
	template <typename T>
	T LoadAsset(std::string_view Path)
	{
		return LoadAssetHandle(T{}, Path);
	}

	// ---- What it is made of ----

	FScene& GetScene() const { return Scene; }
	const FClassRegistry& GetClasses() const { return *Desc.Classes; }

	/** What an entity's objects hold now: an entry per class, the actor's first, with its visible properties. */
	std::vector<FScriptEntry> GetLiveClasses(FEntity Entity) const;

	/** Logs a warning unless the world has logged it before: for what goes wrong in every frame. */
	void WarnOnce(std::string Message);

	// ---- For whoever runs the world ----

	/** After each physics step: starts what is new in the scene, tells who touched whom, and runs FixedTick. */
	void FixedUpdate(double FixedDeltaSeconds);
	/**
	 * Each frame: starts what is new in the scene (the game mode, the player's controller and pawn too, the first
	 * time), tells of the buttons the mouse used, passes the player's input on, moves the pawns of AI controllers,
	 * ticks, and then calls the timers that are due.
	 */
	void Update(double InDeltaSeconds) { RunFrame(InDeltaSeconds, false); }
	/** Each frame while the game is paused: the same for what goes on then. */
	void UpdatePaused(double InDeltaSeconds) { RunFrame(InDeltaSeconds, true); }

private:
	friend class AActor;

	/** Two entities that touch, at least one of which had an actor when they began to. */
	struct FContact
	{
		FEntity A;
		FEntity B;
		bool bTrigger = false;
	};

	/** An object that was made, but has neither its saved values nor begun to play. */
	struct FNewObject
	{
		UObject* Object = nullptr;
		std::vector<FScriptField> Fields;
	};

	template <EAssetType Type>
	TAssetHandle<Type> LoadAssetHandle(TAssetHandle<Type> Kind, std::string_view Path)
	{
		(void)Kind;
		return TAssetHandle<Type>{LoadAssetId(Type, Path)};
	}
	uint32 LoadAssetId(EAssetType Type, std::string_view Path);

	void RunFrame(double InDeltaSeconds, bool bGamePaused);
	/** Makes objects for what is new in the scene, ends those whose entity or class is gone, and starts the new ones.
	 */
	void FollowScene();
	/** Makes the entity's actor object and its components, which then wait in NewObjects. */
	AActor& CreateActor(FEntity Entity);
	/** Makes the actor's components match the entity's list of classes. */
	void UpdateComponents(AActor& Actor);
	/** The entry of the entity's list that names its actor class, or null if none does. */
	const FScriptEntry* FindActorEntry(FEntity Entity);
	/** The class of an entry that derives from Base, or null; says once when there is no such class at all. */
	const UClass* FindEntryClass(const FScriptEntry& Entry, const UClass* Base);
	void ApplyFields(UObject& Object, const std::vector<FScriptField>& Fields);
	/** Gives new objects their saved values, then begins to play them, unless the game is starting. */
	void StartNewObjects();
	/**
	 * Starts the game instance, if this is the first world, and makes the game mode, which makes the player's
	 * controller and pawn, after the scene's objects have their values.
	 */
	void StartGame();
	void SpawnGameMode(const std::string& ClassName);
	/** The class of this scene's rules: its own or the project's, or empty for none. */
	std::string FindGameMode() const;
	void BeginActor(AActor& Actor);
	void BeginComponent(UActorComponent& Component);

	void DestroyActor(AActor& Actor);
	/** Ends an actor, and tells those it touches. Its entity stays. */
	void EndActor(AActor& Actor, EEndPlayReason Reason);
	void EndComponent(UActorComponent& Component, EEndPlayReason Reason);
	/** Frees what was ended, after clearing the properties that point to it. */
	void FreeEndedObjects();

	/** Gives a property what a saved game has of it, or says why not. */
	void LoadSavedValue(std::string_view Slot, const FClassProperty& Property, UObject& Object, const FJson& Json);

	/** Passes on what the latest physics step said of who touches whom, and of joints that broke. */
	void DeliverPhysicsEvents();
	void DeliverJointBreaks();
	void EndContact(FEntity A, FEntity B);
	/** Tells an actor and its components that it started or stopped to touch another. */
	void NotifyContact(AActor& Actor, bool bTrigger, bool bBegin, const FImpact& Impact);

	/** Runs an event of an actor's Blueprint, and of those of its components. */
	void CallBlueprintEvents(AActor& Actor, std::string_view Name, std::span<const FDynamicValue> Arguments);
	/** Lets the Blueprints look at the player's input, and go on with what takes them time. */
	void UpdateBlueprints(bool bGamePaused);
	/** Calls the events of the actors whose buttons the mouse used in this frame. */
	void DeliverButtonEvents();
	/** Tells the Blueprints of a button, and of all above it. */
	void TellOfButton(FEntity Button, EButtonEvent Event);
	/** Tells actors what their animations came to in the last frame (FAnimationPlayback::Events). */
	void DeliverAnimationEvents();

	FScene& Scene;
	FWorldDesc Desc;
	/** In the order they were made. Ended ones stay until FreeEndedObjects. */
	std::vector<std::unique_ptr<AActor>> Actors;
	std::unordered_map<FEntity, AActor*> ActorsByEntity;
	std::vector<FNewObject> NewObjects;
	std::vector<FContact> Contacts;
	std::unordered_set<std::string> Warnings;
	FTimerManager TimerManager;
	FPlayerInput PlayerInput;
	AGameModeBase* GameMode = nullptr;
	/** In the order they were made; ended ones leave at once. */
	std::vector<APlayerController*> PlayerControllers;
	std::vector<AAIController*> AIControllers;
	/** While saved values are set, actors that are made wait for the others. */
	bool bSettingValues = false;
	/** While the game starts, nothing begins to play: the game mode, controller and pawn begin with the scene's. */
	bool bStartingGame = false;
	bool bHasStartedGame = false;
	bool bHasEndedObjects = false;
	bool bEnding = false;
	uint64 DeliveredStep = 0;
	uint64 DeliveredWidgetInput = 0;
	double TimeSeconds = 0.0;
	double UnpausedTimeSeconds = 0.0;
	float DeltaSeconds = 0.0f;
};
