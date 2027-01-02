#include "Gameplay/World.h"

#include "Core/AudioTypes.h"
#include "Core/LandscapeLibrary.h"
#include "Core/Log.h"
#include "Core/SaveGameStore.h"
#include "Core/SceneSerializer.h"
#include "Core/WidgetInput.h"
#include "Gameplay/AIController.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/PlayerController.h"
#include "Platform/Input.h"

#include <algorithm>
#include <array>
#include <utility>

namespace
{
/** Makes the object's properties that point to something that is being destroyed null. */
void ClearPointers(UObject& Object)
{
	for (const FClassProperty* Property : Object.GetClass()->GetProperties())
	{
		if (Property->ClearIfDestroyed != nullptr)
		{
			Property->ClearIfDestroyed(Object);
		}
	}
}

/** Whether a save game keeps a property. Entities and objects are not saved: they are of this level only. */
bool IsSaved(const FClassProperty& Property)
{
	return !Property.HasFlag(EClassPropertyFlags::Transient) && (Property.Get || Property.GetList) &&
		   Property.Type.Kind != EValueKind::Actor;
}

FJson SaveProperty(const FClassProperty& Property, const UObject& Object, IAssetResolver* Assets)
{
	if (!Property.GetList)
	{
		return SaveValue(Property.Get(Object), Assets);
	}
	FJson Json = FJson::array();
	for (const FDynamicValue& Value : Property.GetList(Object))
	{
		Json.push_back(SaveValue(Value, Assets));
	}
	return Json;
}

/** Gives a property what SaveProperty made of it. Returns what is wrong with that, or an empty text. */
std::string LoadProperty(const FClassProperty& Property,
						 UObject& Object,
						 const FJson& Json,
						 IAssetResolver* Assets,
						 const FPropertyContext& Context)
{
	constexpr const char* Missing = "it names something the game does not have";
	if (!Property.SetList)
	{
		FDynamicValue Value = Property.Get(Object);
		const std::string Problem = LoadValue(Json, Value, Assets);
		return !Problem.empty() || Property.Set(Object, Value, Context) ? Problem : Missing;
	}
	if (!Json.is_array())
	{
		return "it must be a list";
	}
	std::vector<FDynamicValue> Values(Json.size(), Property.Example);
	for (size_t Index = 0; Index < Values.size(); ++Index)
	{
		if (std::string Problem = LoadValue(Json[Index], Values[Index], Assets); !Problem.empty())
		{
			return Problem;
		}
	}
	return Property.SetList(Object, Values, Context) ? std::string() : Missing;
}

void CallBlueprintEvent(UObject& Object, std::string_view Name, std::span<const FDynamicValue> Arguments = {})
{
	if (IBlueprintInstance* const Blueprint = Object.GetBlueprint())
	{
		Blueprint->CallEvent(Name, Arguments);
	}
}

/** A Blueprint with an Event Tick ticks, whatever the C++ class above it says. */
void TickForBlueprint(const UObject& Object, FTickFunction& Tick)
{
	Tick.bCanEverTick |= Object.GetBlueprint() != nullptr && Object.GetBlueprint()->HasEvent("Tick");
}
} // namespace

UWorld::UWorld(FScene& InScene, FWorldDesc InDesc) : Scene(InScene), Desc(std::move(InDesc))
{
	PP_CHECKF(Desc.Classes != nullptr, "A world needs to know the classes there are");
	// What happened before the world existed is not its business.
	DeliveredStep = Desc.Physics != nullptr ? Desc.Physics->GetStepCount() : 0;
	DeliveredWidgetInput = Desc.WidgetInput != nullptr ? Desc.WidgetInput->GetUpdateCount() : 0;
	std::vector<std::string> InputWarnings;
	PlayerInput.AddMappings(Desc.PlayerInput, InputWarnings);
	for (std::string& Warning : InputWarnings)
	{
		WarnOnce(std::move(Warning));
	}
	if (Desc.GameInstance != nullptr)
	{
		Desc.GameInstance->World = this;
	}
}

UWorld::~UWorld()
{
	bEnding = true;
	const bool bChangingLevel = IsChangingLevel();
	TimerManager.ClearAllTimers();
	for (size_t Index = 0; Index < Actors.size(); ++Index)
	{
		EndActor(*Actors[Index], bChangingLevel ? EEndPlayReason::LevelTransition : EEndPlayReason::Quit);
	}
	if (UGameInstance* GameInstance = Desc.GameInstance)
	{
		ClearPointers(*GameInstance);
		if (!bChangingLevel && GameInstance->bHasStarted)
		{
			GameInstance->Shutdown();
			CallBlueprintEvent(*GameInstance, "EndPlay");
		}
		if (IBlueprintInstance* const Blueprint = GameInstance->GetBlueprint())
		{
			Blueprint->OnWorldEnds();
		}
		GameInstance->World = nullptr;
	}
}

// ---- Actors ----

AActor* UWorld::SpawnActor(const UClass* Class, const FVector& Location, const FQuat& Rotation)
{
	const char* Problem = nullptr;
	if (Class == nullptr)
	{
		Problem = "no class was given";
	}
	else if (!Class->IsChildOf(AActor::StaticClass()))
	{
		Problem = "its class is not an actor";
	}
	else if (Class->IsAbstract())
	{
		Problem = "its class is abstract";
	}
	else if (bEnding)
	{
		Problem = "the game is ending";
	}
	if (Problem != nullptr)
	{
		const std::string Name = Class != nullptr ? Class->GetName() : std::string("actor");
		PP_LOG(Gameplay, Error, "Cannot spawn a %s: %s", Name.c_str(), Problem);
		return nullptr;
	}
	const FEntity Entity = Scene.CreateEntity(Class->GetName());
	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = Location;
	Transform.Rotation = glm::normalize(Rotation);
	Scene.GetRegistry().AddComponent<FActorClassComponent>(Entity).Classes.push_back({Class->GetName(), {}});
	AActor& Actor = CreateActor(Entity);
	StartNewObjects();
	return &Actor;
}

AActor* UWorld::SpawnPrefab(std::string_view Path, const FVector& Location, const FQuat& Rotation)
{
	if (!Desc.Instantiate || bEnding)
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot spawn '%s': %s",
			   std::string(Path).c_str(),
			   bEnding ? "the game is ending" : "the world has no prefabs");
		return nullptr;
	}
	const std::vector<FEntity> Entities = Desc.Instantiate(Path);
	if (Entities.empty())
	{
		return nullptr;
	}
	if (FTransformComponent* Transform = Scene.GetRegistry().FindComponent<FTransformComponent>(Entities.front()))
	{
		Transform->Position = Location;
		Transform->Rotation = glm::normalize(Rotation);
	}
	for (const FEntity Entity : Entities)
	{
		if (Scene.GetRegistry().HasComponent<FActorClassComponent>(Entity) && !ActorsByEntity.contains(Entity))
		{
			CreateActor(Entity);
		}
	}
	StartNewObjects();
	return GetActor(Entities.front());
}

AActor* UWorld::GetActor(FEntity Entity)
{
	if (const auto Found = ActorsByEntity.find(Entity); Found != ActorsByEntity.end())
	{
		return Found->second;
	}
	if (!Scene.GetRegistry().IsValid(Entity) || bEnding)
	{
		return nullptr;
	}
	AActor& Actor = CreateActor(Entity);
	if (!bSettingValues)
	{
		StartNewObjects();
	}
	return &Actor;
}

AActor* UWorld::FindActor(std::string_view Name)
{
	return GetActor(Scene.FindEntityByName(Name));
}

std::vector<AActor*> UWorld::GetAllActorsOfClass(const UClass* Class) const
{
	std::vector<AActor*> Found;
	for (const std::unique_ptr<AActor>& Actor : Actors)
	{
		const bool bIsPlain = Actor->GetClass() == AActor::StaticClass();
		if (!Actor->bPendingKill && !bIsPlain && Actor->IsA(Class))
		{
			Found.push_back(Actor.get());
		}
	}
	return Found;
}

// ---- The game ----

const FInputState& UWorld::GetInput() const
{
	static const FInputState Nothing;
	return Desc.Input != nullptr ? *Desc.Input : Nothing;
}

APlayerController* UWorld::GetFirstPlayerController() const
{
	return PlayerControllers.empty() ? nullptr : PlayerControllers.front();
}

APawn* UWorld::GetPlayerPawn() const
{
	const APlayerController* Player = GetFirstPlayerController();
	return Player != nullptr ? Player->GetPawn() : nullptr;
}

void UWorld::QuitGame()
{
	if (Desc.Quit)
	{
		Desc.Quit();
	}
}

bool UWorld::OpenLevel(std::string_view Path)
{
	if (!Desc.OpenLevel || bEnding)
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot open the level '%s': %s",
			   std::string(Path).c_str(),
			   bEnding ? "the one that plays is ending already" : "nothing runs this world to change it");
		return false;
	}
	return Desc.OpenLevel(Path);
}

bool UWorld::RestartLevel()
{
	if (!Desc.RestartLevel || bEnding)
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot start the level anew: %s",
			   bEnding ? "it is ending already" : "nothing runs this world to change it");
		return false;
	}
	return Desc.RestartLevel();
}

bool UWorld::PreloadLevel(std::string_view Path)
{
	if (!Desc.PreloadLevel)
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot read the level '%s' in the background: nothing runs this world to do so",
			   std::string(Path).c_str());
		return false;
	}
	return Desc.PreloadLevel(Path);
}

float UWorld::GetPreloadProgress(std::string_view Path) const
{
	return Desc.GetPreloadProgress ? Desc.GetPreloadProgress(Path) : 0.0f;
}

float UWorld::GetLoadingProgress() const
{
	return Desc.GetLoadingProgress ? Desc.GetLoadingProgress() : 1.0f;
}

// ---- Saving ----

bool UWorld::SaveGameToSlot(const USaveGame& SaveGame, std::string_view Slot)
{
	if (Desc.SaveGames == nullptr || SaveGame.GetClass() == nullptr)
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot save the game to '%s': %s",
			   std::string(Slot).c_str(),
			   Desc.SaveGames == nullptr ? "the world has no place for saved games"
										 : "the save game was not made by CreateSaveGameObject");
		return false;
	}
	FSavedGame Saved;
	Saved.ClassName = SaveGame.GetClass()->GetName();
	for (const FClassProperty* Property : SaveGame.GetClass()->GetProperties())
	{
		if (!IsSaved(*Property))
		{
			if (!Property->HasFlag(EClassPropertyFlags::Transient))
			{
				WarnOnce(Saved.ClassName + "'s " + Property->Name +
						 " is not saved: it is an entity or object of this level, which is another the next time");
			}
			continue;
		}
		Saved.Values[Property->Name] = SaveProperty(*Property, SaveGame, Desc.Assets);
	}
	return Desc.SaveGames->Save(Slot, Saved);
}

TUniquePtr<USaveGame> UWorld::LoadGameFromSlot(std::string_view Slot, const UClass* Class)
{
	std::optional<FSavedGame> Saved =
		Desc.SaveGames != nullptr ? Desc.SaveGames->Load(Slot) : std::optional<FSavedGame>();
	if (!Saved)
	{
		return nullptr;
	}
	// The class that was saved may derive from the one that is asked for. One that is gone may have been renamed.
	const std::string Name(Slot);
	if (const UClass* SavedClass = Desc.Classes->Find(Saved->ClassName))
	{
		if (!SavedClass->IsChildOf(Class))
		{
			PP_LOG(Gameplay,
				   Error,
				   "Cannot load the game in '%s': it is a %s, not a %s",
				   Name.c_str(),
				   Saved->ClassName.c_str(),
				   Class->GetName().c_str());
			return nullptr;
		}
		Class = SavedClass;
	}
	if (Class->IsAbstract() || !Class->IsChildOf(USaveGame::StaticClass()))
	{
		PP_LOG(Gameplay,
			   Error,
			   "Cannot load the game in '%s': %s is no class of save games that can be made",
			   Name.c_str(),
			   Class->GetName().c_str());
		return nullptr;
	}
	TUniquePtr<USaveGame> SaveGame(static_cast<USaveGame*>(Class->CreateObject().release()));
	for (const auto& [Key, Json] : Saved->Values.items())
	{
		const FClassProperty* Property = Class->FindProperty(Key);
		if (Property != nullptr && IsSaved(*Property))
		{
			LoadSavedValue(Slot, *Property, *SaveGame, Json);
		}
	}
	return SaveGame;
}

void UWorld::LoadSavedValue(std::string_view Slot, const FClassProperty& Property, UObject& Object, const FJson& Json)
{
	const std::string Problem = LoadProperty(Property, Object, Json, Desc.Assets, {this, Desc.Classes});
	if (!Problem.empty())
	{
		PP_LOG(Gameplay,
			   Warning,
			   "The game in '%s' has a %s that is not used: %s",
			   std::string(Slot).c_str(),
			   Property.Name.c_str(),
			   Problem.c_str());
	}
}

bool UWorld::SaveBlueprintToSlot(const UObject& Object, std::string_view Slot)
{
	if (Desc.SaveGames == nullptr)
	{
		PP_LOG(
			Gameplay, Error, "Cannot save to '%s': the world has no place for saved games", std::string(Slot).c_str());
		return false;
	}
	FSavedGame Saved;
	Saved.ClassName = Object.GetClass()->GetName();
	for (const FClassProperty* Property : Object.GetClass()->GetProperties())
	{
		if (Property->HasFlag(EClassPropertyFlags::Blueprint) && IsSaved(*Property))
		{
			Saved.Values[Property->Name] = SaveProperty(*Property, Object, Desc.Assets);
		}
	}
	return Desc.SaveGames->Save(Slot, Saved);
}

bool UWorld::LoadBlueprintFromSlot(UObject& Object, std::string_view Slot)
{
	const std::optional<FSavedGame> Saved =
		Desc.SaveGames != nullptr ? Desc.SaveGames->Load(Slot) : std::optional<FSavedGame>();
	if (!Saved)
	{
		return false;
	}
	for (const auto& [Key, Json] : Saved->Values.items())
	{
		const FClassProperty* const Property = Object.GetClass()->FindProperty(Key);
		if (Property != nullptr && Property->HasFlag(EClassPropertyFlags::Blueprint) && IsSaved(*Property))
		{
			LoadSavedValue(Slot, *Property, Object, Json);
		}
	}
	return true;
}

bool UWorld::DoesSaveGameExist(std::string_view Slot) const
{
	return Desc.SaveGames != nullptr && Desc.SaveGames->Exists(Slot);
}

bool UWorld::DeleteGameInSlot(std::string_view Slot)
{
	return Desc.SaveGames != nullptr && Desc.SaveGames->Delete(Slot);
}

TArray<FString> UWorld::GetSaveGameSlots() const
{
	return Desc.SaveGames != nullptr ? Desc.SaveGames->GetSlots() : TArray<FString>();
}

bool UWorld::SetGamePaused(bool bPaused)
{
	if (!Desc.SetPaused)
	{
		return false;
	}
	Desc.SetPaused(bPaused);
	return true;
}

// ---- Physics ----

bool UWorld::LineTraceSingle(
	FHitResult& OutHit, const FVector& Start, const FVector& End, const AActor* Ignored, uint32 Layers)
{
	OutHit = FHitResult();
	const float Length = glm::distance(Start, End);
	FRaycastHit Hit;
	if (Desc.Physics == nullptr || Length <= 0.0f ||
		!Desc.Physics->Raycast(
			Start, End - Start, Length, Hit, Ignored != nullptr ? Ignored->GetEntity() : NullEntity, Layers))
	{
		return false;
	}
	OutHit = {GetActor(Hit.Entity), Hit.Position, Hit.Normal, Hit.Distance, GetActor(Hit.Collider)};
	return true;
}

std::optional<float> UWorld::GetLandscapeHeight(const FVector& Location) const
{
	return Desc.Landscapes != nullptr ? FindLandscapeHeight(Scene, *Desc.Landscapes, Location) : std::nullopt;
}

std::vector<AActor*> UWorld::SphereOverlapActors(const FVector& Center, float Radius, uint32 Layers)
{
	std::vector<AActor*> Found;
	if (Desc.Physics != nullptr)
	{
		for (const FEntity Entity : Desc.Physics->OverlapSphere(Center, Radius, Layers))
		{
			if (AActor* Actor = GetActor(Entity))
			{
				Found.push_back(Actor);
			}
		}
	}
	return Found;
}

// ---- Sounds and other assets ----

bool UWorld::PlaySound2D(FSoundAsset Sound, float Volume, ESoundGroup Group)
{
	return Desc.Audio != nullptr && Desc.Audio->PlayOneShot(Sound.Id, Volume, Group);
}

bool UWorld::PlaySoundAtLocation(FSoundAsset Sound, const FVector& Location, float Volume, ESoundGroup Group)
{
	return Desc.Audio != nullptr && Desc.Audio->PlayOneShotAt(Sound.Id, Location, Volume, Group);
}

void UWorld::SetSoundGroupVolume(ESoundGroup Group, float Volume)
{
	if (Desc.Audio != nullptr)
	{
		Desc.Audio->SetGroupVolume(Group, Volume);
	}
}

float UWorld::GetSoundGroupVolume(ESoundGroup Group) const
{
	return Desc.Audio != nullptr ? Desc.Audio->GetGroupVolume(Group) : 1.0f;
}

void UWorld::SetMasterVolume(float Volume)
{
	if (Desc.Audio != nullptr)
	{
		Desc.Audio->SetMasterVolume(Volume);
	}
}

float UWorld::GetMasterVolume() const
{
	return Desc.Audio != nullptr ? Desc.Audio->GetMasterVolume() : 1.0f;
}

uint32 UWorld::LoadAssetId(EAssetType Type, std::string_view Path)
{
	return Desc.LoadAsset ? Desc.LoadAsset(Type, Path) : InvalidAssetId;
}

// ---- What it is made of ----

std::vector<FScriptEntry> UWorld::GetLiveClasses(FEntity Entity) const
{
	std::vector<FScriptEntry> Live;
	const auto Found = ActorsByEntity.find(Entity);
	if (Found == ActorsByEntity.end())
	{
		return Live;
	}
	const auto AddObject = [&Live](const UObject& Object)
	{
		FScriptEntry& Entry = Live.emplace_back();
		Entry.ClassName = Object.GetClass()->GetName();
		for (const FClassProperty* Property : Object.GetClass()->GetProperties())
		{
			if (Property->HasFlag(EClassPropertyFlags::Visible) && Property->Get)
			{
				Entry.Fields.push_back({Property->Name, Property->Get(Object)});
			}
		}
	};
	const AActor& Actor = *Found->second;
	if (Actor.GetClass() != AActor::StaticClass())
	{
		AddObject(Actor);
	}
	for (const std::unique_ptr<UActorComponent>& Component : Actor.Components)
	{
		if (!Component->bPendingKill)
		{
			AddObject(*Component);
		}
	}
	return Live;
}

// ---- Running ----

void UWorld::FixedUpdate(double FixedDeltaSeconds)
{
	FollowScene();
	DeliverPhysicsEvents();
	const size_t NumActors = Actors.size();
	for (size_t Index = 0; Index < NumActors; ++Index)
	{
		if (!Actors[Index]->bPendingKill)
		{
			Actors[Index]->FixedTick(static_cast<float>(FixedDeltaSeconds));
		}
	}
	FreeEndedObjects();
}

void UWorld::RunFrame(double InDeltaSeconds, bool bGamePaused)
{
	DeltaSeconds = static_cast<float>(InDeltaSeconds);
	UnpausedTimeSeconds += InDeltaSeconds;
	TimeSeconds += bGamePaused ? 0.0 : InDeltaSeconds;
	FollowScene();
	DeliverButtonEvents();
	DeliverAnimationEvents();
	// Input first, so that pawns move in the frame their keys are pressed.
	const std::vector<APlayerController*> Players = PlayerControllers;
	for (APlayerController* Player : Players)
	{
		if (!Player->bPendingKill)
		{
			Player->TickPlayerInput(bGamePaused);
		}
	}
	if (Desc.CaptureMouse)
	{
		const APlayerController* Player = GetFirstPlayerController();
		Desc.CaptureMouse(Player != nullptr && !Player->bPendingKill && !Player->bShowMouseCursor);
	}
	if (!bGamePaused)
	{
		const std::vector<AAIController*> Computers = AIControllers;
		for (AAIController* Computer : Computers)
		{
			if (!Computer->bPendingKill)
			{
				Computer->TickMovement(DeltaSeconds);
			}
		}
	}
	UpdateBlueprints(bGamePaused);
	// What is spawned from here on ticks from the next frame on.
	const size_t NumActors = Actors.size();
	for (size_t Index = 0; Index < NumActors; ++Index)
	{
		AActor& Actor = *Actors[Index];
		float Seconds = 0.0f;
		if (!Actor.bPendingKill && Actor.PrimaryActorTick.Advance(DeltaSeconds, bGamePaused, Seconds))
		{
			Actor.Tick(Seconds);
			CallBlueprintEvent(Actor, "Tick", std::array<FDynamicValue, 1>{Seconds});
		}
		for (size_t Part = 0; Part < Actor.Components.size() && !Actor.bPendingKill; ++Part)
		{
			UActorComponent& Component = *Actor.Components[Part];
			if (!Component.bPendingKill && Component.PrimaryComponentTick.Advance(DeltaSeconds, bGamePaused, Seconds))
			{
				Component.TickComponent(Seconds);
				CallBlueprintEvent(Component, "Tick", std::array<FDynamicValue, 1>{Seconds});
			}
		}
	}
	if (!bGamePaused)
	{
		TimerManager.Tick(DeltaSeconds);
	}
	FreeEndedObjects();
}

void UWorld::FollowScene()
{
	FRegistry& Registry = Scene.GetRegistry();
	const size_t NumActors = Actors.size();
	for (size_t Index = 0; Index < NumActors; ++Index)
	{
		AActor& Actor = *Actors[Index];
		if (Actor.bPendingKill)
		{
			continue;
		}
		if (!Registry.IsValid(Actor.Entity))
		{
			EndActor(Actor, EEndPlayReason::Destroyed);
			continue;
		}
		const FScriptEntry* Entry = FindActorEntry(Actor.Entity);
		if (Actor.Class->GetName() != (Entry != nullptr ? Entry->ClassName : AActor::StaticClass()->GetName()))
		{
			// The entity is another class of actor now, or none: it gets a new object below or when it is asked for.
			EndActor(Actor, EEndPlayReason::RemovedFromWorld);
			continue;
		}
		UpdateComponents(Actor);
	}

	std::vector<FEntity> NewEntities;
	Registry.ForEach<FActorClassComponent>(
		[this, &NewEntities](FEntity Entity, const FActorClassComponent& Classes)
		{
			if (!Classes.Classes.empty() && !ActorsByEntity.contains(Entity))
			{
				NewEntities.push_back(Entity);
			}
		});
	// In the order of the scene, which created them in that order.
	std::sort(NewEntities.begin(), NewEntities.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	for (const FEntity Entity : NewEntities)
	{
		CreateActor(Entity);
	}
	if (!bHasStartedGame)
	{
		bHasStartedGame = true;
		StartGame();
	}
	StartNewObjects();
}

void UWorld::StartGame()
{
	// Nothing begins to play before the player has a pawn.
	bStartingGame = true;
	if (UGameInstance* GameInstance = Desc.GameInstance; GameInstance != nullptr && !GameInstance->bHasStarted)
	{
		GameInstance->bHasStarted = true;
		GameInstance->Init();
		CallBlueprintEvent(*GameInstance, "BeginPlay");
	}
	if (const std::string ClassName = FindGameMode(); !ClassName.empty())
	{
		SpawnGameMode(ClassName);
	}
	bStartingGame = false;
}

std::string UWorld::FindGameMode() const
{
	const FWorldSettingsComponent* Settings = nullptr;
	// It goes from the last to the first.
	Scene.GetRegistry().ForEach<FWorldSettingsComponent>([&Settings](FEntity, const FWorldSettingsComponent& Candidate)
														 { Settings = &Candidate; });
	if (Settings == nullptr || Settings->GameMode.empty())
	{
		return Desc.GameMode;
	}
	return Settings->GameMode == FWorldSettingsComponent::NoGameMode ? std::string() : Settings->GameMode;
}

void UWorld::SpawnGameMode(const std::string& ClassName)
{
	const UClass* Class = Desc.Classes->Find(ClassName);
	if (Class == nullptr || !Class->IsChildOf(AGameModeBase::StaticClass()) || Class->IsAbstract())
	{
		WarnOnce("The game mode " + ClassName + " is " +
				 (Class == nullptr ? "no class of the game"
								   : (Class->IsAbstract() ? "an abstract class" : "no game mode (AGameModeBase)")) +
				 ": the game plays without one");
		return;
	}
	// The scene's actors get their values first, so that the game mode sees which pawn the player is to have.
	StartNewObjects();
	GameMode = static_cast<AGameModeBase*>(SpawnActor(Class));
	if (GameMode != nullptr)
	{
		if (APlayerController* Player = GameMode->SpawnPlayerController())
		{
			GameMode->PostLogin(Player);
		}
	}
}

const FScriptEntry* UWorld::FindActorEntry(FEntity Entity)
{
	const FActorClassComponent* Component = Scene.GetRegistry().FindComponent<FActorClassComponent>(Entity);
	if (Component == nullptr)
	{
		return nullptr;
	}
	const FScriptEntry* Found = nullptr;
	for (const FScriptEntry& Entry : Component->Classes)
	{
		if (FindEntryClass(Entry, AActor::StaticClass()) == nullptr)
		{
			continue;
		}
		if (Found != nullptr)
		{
			WarnOnce("An entity is one actor, so one that is a " + Found->ClassName + " cannot be a " +
					 Entry.ClassName + " too");
			break;
		}
		Found = &Entry;
	}
	return Found;
}

const UClass* UWorld::FindEntryClass(const FScriptEntry& Entry, const UClass* Base)
{
	if (Entry.ClassName.empty())
	{
		return nullptr;
	}
	const UClass* Class = Desc.Classes->Find(Entry.ClassName);
	if (Class == nullptr || Class->IsAbstract())
	{
		WarnOnce(Class == nullptr
					 ? "The game has no class called " + Entry.ClassName + ": the entities that have it do without"
					 : "The class " + Entry.ClassName + " is abstract: the entities that have it do without");
		return nullptr;
	}
	return Class->IsChildOf(Base) ? Class : nullptr;
}

AActor& UWorld::CreateActor(FEntity Entity)
{
	const FScriptEntry* Entry = FindActorEntry(Entity);
	const UClass* Class = Entry != nullptr ? Desc.Classes->Find(Entry->ClassName) : AActor::StaticClass();
	AActor* Actor = static_cast<AActor*>(Class->CreateObject().release());
	Actors.emplace_back(Actor);
	NewObjects.push_back({Actor, Entry != nullptr ? Entry->Fields : std::vector<FScriptField>()});
	Actor->World = this;
	Actor->Scene = &Scene;
	Actor->Entity = Entity;
	ActorsByEntity[Entity] = Actor;
	if (APlayerController* Player = Cast<APlayerController>(Actor))
	{
		PlayerControllers.push_back(Player);
	}
	else if (AAIController* Computer = Cast<AAIController>(Actor))
	{
		AIControllers.push_back(Computer);
	}
	UpdateComponents(*Actor);
	return *Actor;
}

void UWorld::UpdateComponents(AActor& Actor)
{
	// Each entry keeps the first object of its class that no earlier entry has, so the others go on undisturbed when
	// one is added, removed or moved.
	std::vector<UActorComponent*> Unclaimed;
	for (const std::unique_ptr<UActorComponent>& Component : Actor.Components)
	{
		if (Component->bFromEntity && !Component->bPendingKill)
		{
			Unclaimed.push_back(Component.get());
		}
	}
	if (const FActorClassComponent* Component = Actor.FindComponent<FActorClassComponent>().Get())
	{
		for (const FScriptEntry& Entry : Component->Classes)
		{
			const UClass* Class = FindEntryClass(Entry, UActorComponent::StaticClass());
			if (Class == nullptr)
			{
				continue;
			}
			const auto Kept = std::find_if(Unclaimed.begin(),
										   Unclaimed.end(),
										   [&Entry](const UActorComponent* Candidate)
										   { return Candidate->GetClass()->GetName() == Entry.ClassName; });
			if (Kept != Unclaimed.end())
			{
				Unclaimed.erase(Kept);
				continue;
			}
			UActorComponent* Added = Actor.AddNewComponent(Class, Class->GetName());
			Added->bFromEntity = true;
			NewObjects.push_back({Added, Entry.Fields});
		}
	}
	for (UActorComponent* Component : Unclaimed)
	{
		EndComponent(*Component, EEndPlayReason::RemovedFromWorld);
	}
}

void UWorld::ApplyFields(UObject& Object, const std::vector<FScriptField>& Fields)
{
	const UClass& Class = *Object.GetClass();
	for (const FScriptField& Field : Fields)
	{
		const FClassProperty* Property = Class.FindProperty(Field.Name);
		const bool bEditable = Property != nullptr && Property->HasFlag(EClassPropertyFlags::Edit);
		if (!bEditable || !Property->Set || !Property->Set(Object, Field.Value, {this, Desc.Classes}))
		{
			WarnOnce("The value saved for " + Class.GetName() + "'s " + Field.Name + " is not used: " +
					 (bEditable ? "the property cannot hold it" : "the class has no editable property of that name"));
		}
	}
}

void UWorld::StartNewObjects()
{
	// First every object gets its values. They may name entities whose actors are made only now, and join the list.
	bSettingValues = true;
	for (size_t Index = 0; Index < NewObjects.size(); ++Index)
	{
		const std::vector<FScriptField> Fields = std::exchange(NewObjects[Index].Fields, {});
		ApplyFields(*NewObjects[Index].Object, Fields);
	}
	bSettingValues = false;
	if (bStartingGame)
	{
		return;
	}

	// Then they begin to play. What they make while they do starts in calls of its own.
	const std::vector<FNewObject> Starting = std::exchange(NewObjects, {});
	for (const FNewObject& New : Starting)
	{
		if (AActor* Actor = Cast<AActor>(New.Object))
		{
			BeginActor(*Actor);
		}
		else if (UActorComponent* Component = Cast<UActorComponent>(New.Object);
				 Component != nullptr && Component->Owner->bHasBegunPlay)
		{
			BeginComponent(*Component);
		}
	}
}

void UWorld::BeginActor(AActor& Actor)
{
	if (Actor.bHasBegunPlay || Actor.bPendingKill)
	{
		return;
	}
	Actor.bHasBegunPlay = true;
	if (Actor.InitialLifeSpan > 0.0f)
	{
		Actor.SetLifeSpan(Actor.InitialLifeSpan);
	}
	for (size_t Index = 0; Index < Actor.Components.size() && !Actor.bPendingKill; ++Index)
	{
		BeginComponent(*Actor.Components[Index]);
	}
	if (APawn* Pawn = Cast<APawn>(&Actor))
	{
		Pawn->SpawnDefaultController();
	}
	if (!Actor.bPendingKill)
	{
		TickForBlueprint(Actor, Actor.PrimaryActorTick);
		Actor.BeginPlay();
		CallBlueprintEvent(Actor, "BeginPlay");
	}
}

void UWorld::BeginComponent(UActorComponent& Component)
{
	if (!Component.bHasBegunPlay && !Component.bPendingKill)
	{
		Component.bHasBegunPlay = true;
		TickForBlueprint(Component, Component.PrimaryComponentTick);
		Component.BeginPlay();
		CallBlueprintEvent(Component, "BeginPlay");
	}
}

// ---- Ending ----

void UWorld::DestroyActor(AActor& Actor)
{
	if (Actor.bPendingKill)
	{
		return;
	}
	const FEntity Entity = Actor.Entity;
	std::vector<FEntity> Entities{Entity};
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		if (Scene.GetRegistry().IsValid(Entities[Index]))
		{
			const std::vector<FEntity>& Children = Scene.GetChildren(Entities[Index]);
			Entities.insert(Entities.end(), Children.begin(), Children.end());
		}
	}
	for (const FEntity Ended : Entities)
	{
		if (const auto Found = ActorsByEntity.find(Ended); Found != ActorsByEntity.end())
		{
			EndActor(*Found->second, EEndPlayReason::Destroyed);
		}
	}
	if (Scene.GetRegistry().IsValid(Entity))
	{
		Scene.DestroyEntity(Entity);
	}
}

void UWorld::EndActor(AActor& Actor, EEndPlayReason Reason)
{
	if (Actor.bPendingKill)
	{
		return;
	}
	Actor.bPendingKill = true;
	bHasEndedObjects = true;
	TimerManager.ClearAllTimersForObject(&Actor);
	if (!bEnding)
	{
		// Physics reports the end of a contact after the entity is gone, when there is no actor to tell of any more.
		std::vector<FContact> Ended;
		std::erase_if(Contacts,
					  [&Actor, &Ended](const FContact& Contact)
					  {
						  const bool bIsOne = Contact.A == Actor.Entity || Contact.B == Actor.Entity;
						  if (bIsOne)
						  {
							  Ended.push_back(Contact);
						  }
						  return bIsOne;
					  });
		for (const FContact& Contact : Ended)
		{
			const auto Other = ActorsByEntity.find(Contact.A == Actor.Entity ? Contact.B : Contact.A);
			if (Other != ActorsByEntity.end())
			{
				FImpact Impact;
				Impact.Other = &Actor;
				NotifyContact(*Other->second, Contact.bTrigger, false, Impact);
			}
		}
		if (const APawn* Pawn = Cast<APawn>(&Actor); Pawn != nullptr && Pawn->GetController() != nullptr)
		{
			Pawn->GetController()->LosePawn();
		}
	}
	if (Actor.bHasBegunPlay)
	{
		Actor.EndPlay(Reason);
		CallBlueprintEvent(Actor, "EndPlay");
	}
	for (size_t Index = 0; Index < Actor.Components.size(); ++Index)
	{
		EndComponent(*Actor.Components[Index], Reason);
	}
	ActorsByEntity.erase(Actor.Entity);
	std::erase_if(PlayerControllers, [&Actor](const APlayerController* Player) { return Player == &Actor; });
	std::erase_if(AIControllers, [&Actor](const AAIController* Computer) { return Computer == &Actor; });
	if (GameMode == &Actor)
	{
		GameMode = nullptr;
	}
}

void UWorld::EndComponent(UActorComponent& Component, EEndPlayReason Reason)
{
	if (Component.bPendingKill)
	{
		return;
	}
	Component.bPendingKill = true;
	bHasEndedObjects = true;
	TimerManager.ClearAllTimersForObject(&Component);
	if (Component.bHasBegunPlay)
	{
		Component.EndPlay(Reason);
		CallBlueprintEvent(Component, "EndPlay");
	}
}

void UWorld::FreeEndedObjects()
{
	if (!bHasEndedObjects)
	{
		return;
	}
	bHasEndedObjects = false;
	if (Desc.GameInstance != nullptr)
	{
		ClearPointers(*Desc.GameInstance);
	}
	for (const std::unique_ptr<AActor>& Actor : Actors)
	{
		if (Actor->bPendingKill)
		{
			continue;
		}
		ClearPointers(*Actor);
		for (const std::unique_ptr<UActorComponent>& Component : Actor->Components)
		{
			ClearPointers(*Component);
		}
		std::erase_if(Actor->Components, [](const auto& Component) { return Component->bPendingKill; });
	}
	std::erase_if(Actors, [](const std::unique_ptr<AActor>& Actor) { return Actor->bPendingKill; });
}

// ---- Contacts ----

void UWorld::DeliverPhysicsEvents()
{
	if (Desc.Physics == nullptr || Desc.Physics->GetStepCount() == DeliveredStep)
	{
		return;
	}
	DeliveredStep = Desc.Physics->GetStepCount();
	for (const FCollisionEvent& Event : Desc.Physics->GetCollisionEvents())
	{
		if (Event.Type == ECollisionEventType::End)
		{
			EndContact(Event.EntityA, Event.EntityB);
			continue;
		}
		// Two entities that are nothing to gameplay code stay that way.
		if (!ActorsByEntity.contains(Event.EntityA) && !ActorsByEntity.contains(Event.EntityB))
		{
			continue;
		}
		AActor* ActorA = GetActor(Event.EntityA);
		AActor* ActorB = GetActor(Event.EntityB);
		if (ActorA == nullptr || ActorB == nullptr)
		{
			continue;
		}
		Contacts.push_back({Event.EntityA, Event.EntityB, Event.bTrigger});
		FImpact Impact;
		Impact.Other = ActorB;
		Impact.Location = Event.Position;
		Impact.Normal = Event.Normal;
		Impact.Speed = Event.Speed;
		Impact.Impulse = Event.Impulse;
		Impact.Collider = Event.ColliderA.IsNull() ? ActorA : GetActor(Event.ColliderA);
		Impact.OtherCollider = Event.ColliderB.IsNull() ? ActorB : GetActor(Event.ColliderB);
		NotifyContact(*ActorA, Event.bTrigger, true, Impact);
		// The first may have destroyed either.
		if (!ActorA->bPendingKill)
		{
			Impact.Other = ActorA;
			Impact.Normal = -Impact.Normal;
			std::swap(Impact.Collider, Impact.OtherCollider);
			NotifyContact(*ActorB, Event.bTrigger, true, Impact);
		}
	}
	DeliverJointBreaks();
}

void UWorld::DeliverJointBreaks()
{
	for (const FJointBreakEvent& Event : Desc.Physics->GetJointBreakEvents())
	{
		// Each hears of it once, whichever of them has the joint.
		std::vector<FEntity> Entities;
		for (const FEntity Entity : {Event.Joint, Event.EntityA, Event.EntityB})
		{
			if (ActorsByEntity.contains(Entity) &&
				std::find(Entities.begin(), Entities.end(), Entity) == Entities.end())
			{
				Entities.push_back(Entity);
			}
		}
		for (const FEntity Entity : Entities)
		{
			AActor* const Joint = GetActor(Event.Joint);
			AActor* const Actor = GetActor(Entity);
			if (Joint == nullptr || Actor == nullptr)
			{
				continue;
			}
			Actor->NotifyJointBroken(Joint);
			for (size_t Index = 0; Index < Actor->Components.size() && !Actor->bPendingKill; ++Index)
			{
				if (!Actor->Components[Index]->bPendingKill)
				{
					Actor->Components[Index]->NotifyJointBroken(Joint);
				}
			}
			CallBlueprintEvents(*Actor, "JointBroken", std::array<FDynamicValue, 1>{Joint->GetEntity()});
		}
	}
}

void UWorld::EndContact(FEntity A, FEntity B)
{
	const auto Found =
		std::find_if(Contacts.begin(),
					 Contacts.end(),
					 [A, B](const FContact& Contact)
					 { return (Contact.A == A && Contact.B == B) || (Contact.A == B && Contact.B == A); });
	if (Found == Contacts.end())
	{
		return;
	}
	const bool bTrigger = Found->bTrigger;
	Contacts.erase(Found);
	const auto ActorA = ActorsByEntity.find(A);
	const auto ActorB = ActorsByEntity.find(B);
	if (ActorA == ActorsByEntity.end() || ActorB == ActorsByEntity.end())
	{
		return;
	}
	AActor& First = *ActorA->second;
	AActor& Second = *ActorB->second;
	FImpact Impact;
	Impact.Other = &Second;
	NotifyContact(First, bTrigger, false, Impact);
	Impact.Other = &First;
	NotifyContact(Second, bTrigger, false, Impact);
}

void UWorld::NotifyContact(AActor& Actor, bool bTrigger, bool bBegin, const FImpact& Impact)
{
	const auto Notify = [&Impact, bTrigger, bBegin](auto& Receiver)
	{
		if (Receiver.IsPendingKill())
		{
			return;
		}
		if (bTrigger)
		{
			bBegin ? Receiver.NotifyActorBeginOverlap(Impact.Other) : Receiver.NotifyActorEndOverlap(Impact.Other);
		}
		else
		{
			bBegin ? Receiver.NotifyImpact(Impact) : Receiver.NotifyEndHit(Impact.Other);
		}
	};
	Notify(Actor);
	for (size_t Index = 0; Index < Actor.Components.size() && !Actor.bPendingKill; ++Index)
	{
		Notify(*Actor.Components[Index]);
	}
	const FEntity Other = Impact.Other->GetEntity();
	if (!bTrigger && bBegin)
	{
		CallBlueprintEvents(
			Actor,
			"Hit",
			std::array<FDynamicValue, 5>{Other, Impact.Location, Impact.Normal, Impact.Speed, Impact.Impulse});
		return;
	}
	CallBlueprintEvents(
		Actor, bTrigger ? (bBegin ? "BeginOverlap" : "EndOverlap") : "EndHit", std::array<FDynamicValue, 1>{Other});
}

// ---- Blueprints ----

void UWorld::CallBlueprintEvents(AActor& Actor, std::string_view Name, std::span<const FDynamicValue> Arguments)
{
	if (!Actor.bPendingKill)
	{
		CallBlueprintEvent(Actor, Name, Arguments);
	}
	for (size_t Index = 0; Index < Actor.Components.size() && !Actor.bPendingKill; ++Index)
	{
		if (!Actor.Components[Index]->bPendingKill)
		{
			CallBlueprintEvent(*Actor.Components[Index], Name, Arguments);
		}
	}
}

void UWorld::UpdateBlueprints(bool bGamePaused)
{
	const auto Update = [this, bGamePaused](UObject& Object)
	{
		if (IBlueprintInstance* const Blueprint = Object.bPendingKill ? nullptr : Object.GetBlueprint())
		{
			Blueprint->Update(DeltaSeconds, bGamePaused);
		}
	};
	if (UGameInstance* const GameInstance = Desc.GameInstance)
	{
		Update(*GameInstance);
		if (!bGamePaused)
		{
			CallBlueprintEvent(*GameInstance, "Tick", std::array<FDynamicValue, 1>{DeltaSeconds});
		}
	}
	const size_t NumActors = Actors.size();
	for (size_t Index = 0; Index < NumActors; ++Index)
	{
		AActor& Actor = *Actors[Index];
		Update(Actor);
		for (size_t Part = 0; Part < Actor.Components.size() && !Actor.bPendingKill; ++Part)
		{
			Update(*Actor.Components[Part]);
		}
	}
}

void UWorld::TellOfButton(FEntity Button, EButtonEvent Event)
{
	const FRegistry& Registry = Scene.GetRegistry();
	std::vector<FEntity> Above;
	for (FEntity Each = Registry.IsValid(Button) ? Button : NullEntity; !Each.IsNull(); Each = Scene.GetParent(Each))
	{
		Above.push_back(Each);
	}
	const std::array<FDynamicValue, 2> Arguments = {Button, std::string(LexToString(Event))};
	for (const FEntity Each : Above)
	{
		if (const auto Found = ActorsByEntity.find(Each); Found != ActorsByEntity.end())
		{
			CallBlueprintEvents(*Found->second, "ButtonEvent", Arguments);
		}
	}
}

void UWorld::DeliverButtonEvents()
{
	if (Desc.WidgetInput == nullptr || Desc.WidgetInput->GetUpdateCount() == DeliveredWidgetInput)
	{
		return;
	}
	DeliveredWidgetInput = Desc.WidgetInput->GetUpdateCount();
	for (const FButtonEvent& Event : Desc.WidgetInput->GetEvents())
	{
		TellOfButton(Event.Button, Event.Type);
		// Without an actor, nobody else has asked for the button's events.
		const auto Found = ActorsByEntity.find(Event.Button);
		if (Found == ActorsByEntity.end() || Found->second->bPendingKill)
		{
			continue;
		}
		const AActor& Button = *Found->second;
		switch (Event.Type)
		{
			case EButtonEvent::Hovered:
				Button.OnHovered.Broadcast();
				break;
			case EButtonEvent::Unhovered:
				Button.OnUnhovered.Broadcast();
				break;
			case EButtonEvent::Pressed:
				Button.OnPressed.Broadcast();
				break;
			case EButtonEvent::Released:
				Button.OnReleased.Broadcast();
				break;
			case EButtonEvent::Clicked:
				Button.OnClicked.Broadcast();
				break;
		}
	}
}

void UWorld::DeliverAnimationEvents()
{
	// Found first: what hears of one may change what plays, and the scene.
	std::vector<std::pair<FEntity, std::string>> Events;
	const auto Gather = [&Events](FEntity Entity, const FAnimationPlayback& Playback)
	{
		for (const std::string& Event : Playback.Events)
		{
			Events.emplace_back(Entity, Event);
		}
	};
	const FRegistry& Registry = Scene.GetRegistry();
	Registry.ForEach<FAnimationPlayerComponent>(Gather);
	Registry.ForEach<FAnimationLayerComponent>(Gather);
	for (const auto& [Entity, Event] : Events)
	{
		std::vector<FEntity> Above;
		for (FEntity Each = Registry.IsValid(Entity) ? Entity : NullEntity; !Each.IsNull();
			 Each = Scene.GetParent(Each))
		{
			Above.push_back(Each);
		}
		for (const FEntity Each : Above)
		{
			const auto Found = ActorsByEntity.find(Each);
			if (Found == ActorsByEntity.end() || Found->second->bPendingKill)
			{
				continue;
			}
			AActor& Actor = *Found->second;
			AActor* const Model = GetActor(Entity);
			if (Model == nullptr || Model->bPendingKill)
			{
				break;
			}
			Actor.NotifyAnimationEvent(Event, Model);
			for (size_t Index = 0; Index < Actor.Components.size() && !Actor.bPendingKill; ++Index)
			{
				if (!Actor.Components[Index]->bPendingKill)
				{
					Actor.Components[Index]->NotifyAnimationEvent(Event, Model);
				}
			}
			CallBlueprintEvents(Actor, "AnimationEvent", std::array<FDynamicValue, 2>{Event, Entity});
		}
	}
}

void UWorld::WarnOnce(std::string Message)
{
	const auto [Added, bNew] = Warnings.insert(std::move(Message));
	if (bNew)
	{
		PP_LOG(Gameplay, Warning, "%s", Added->c_str());
	}
}
