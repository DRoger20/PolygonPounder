#include "Gameplay/GameplayHost.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Gameplay/GameModule.h"

#include <string>
#include <utility>

FGameplayHost::FGameplayHost(bool bInReloads) : bReloads(bInReloads)
{
	// The components every scene has are the program's own, whoever uses them first (see ITypeIdTable). The others are
	// since RegisterEngineTypes.
	GetComponentTypeId<FNameComponent>();
	GetComponentTypeId<FHierarchyComponent>();
}

FGameplayHost::~FGameplayHost()
{
	PP_CHECKF(World == nullptr, "The game's code goes while a world still runs it");
}

bool FGameplayHost::LoadModule(const std::filesystem::path& File)
{
	PP_CHECKF(World == nullptr, "Cannot replace the game's code while a world runs it");
	std::string Error;
	std::unique_ptr<FGameModule> Loaded = FGameModule::Load(File, bReloads, Error);
	if (!Loaded)
	{
		PP_LOG(Gameplay, Error, "Cannot load the game's code from %s: %s", PathToUtf8(File).c_str(), Error.c_str());
		return false;
	}
	if (Module)
	{
		for (const UClass* Class : Module->GetClasses())
		{
			Classes.Remove(Class);
		}
		Module.reset();
	}
	Module = std::move(Loaded);
	Module->Start();
	for (const UClass* Class : Module->GetClasses())
	{
		Classes.Add(Class);
	}
	return true;
}

FGameplaySessionSystem::FGameplaySessionSystem(FGameplayHost& InHost, FScene& InScene, const FGameplaySessionDesc& Desc)
	: Host(InHost), Scene(InScene)
{
	PP_CHECKF(Host.World == nullptr, "The game's code runs in one world at a time");
	FWorldDesc WorldDesc;
	WorldDesc.Classes = &Host.Classes;
	WorldDesc.Physics = Desc.Physics;
	WorldDesc.Audio = Desc.Audio;
	WorldDesc.Input = Desc.Input;
	WorldDesc.WidgetInput = Desc.WidgetInput;
	WorldDesc.GameMode = Desc.GameMode;
	WorldDesc.PlayerInput = Desc.PlayerInput;
	if (Desc.Assets != nullptr)
	{
		WorldDesc.LoadAsset = [Assets = Desc.Assets](EAssetType Type, std::string_view Path)
		{ return Assets->Load(Type, Path); };
	}
	if (Desc.Assets != nullptr && Desc.Types != nullptr)
	{
		Prefabs = std::make_unique<FPrefabSpawner>(*Desc.Types, *Desc.Assets, "Gameplay");
		WorldDesc.Instantiate = [this](std::string_view Path) { return Prefabs->Spawn(Scene, Path); };
	}
	if (Desc.Loop != nullptr)
	{
		WorldDesc.Quit = [Loop = Desc.Loop]() { Loop->RequestQuit(); };
		WorldDesc.SetPaused = [Loop = Desc.Loop](bool bPaused) { Loop->SetPaused(bPaused); };
		WorldDesc.IsPaused = [Loop = Desc.Loop]() { return Loop->IsPaused(); };
		WorldDesc.CaptureMouse = [Loop = Desc.Loop](bool bCaptured) { Loop->SetWantsMouseCapture(bCaptured); };
	}
	World = std::make_unique<UWorld>(Scene, std::move(WorldDesc));
	Host.World = World.get();
}

FGameplaySessionSystem::~FGameplaySessionSystem()
{
	World.reset();
	Host.World = nullptr;
	Scene.GetRegistry().RemoveForeignComponents();
}

void FGameplaySessionSystem::OnFixedUpdate(FScene& InScene, double FixedDeltaSeconds)
{
	(void)InScene;
	World->FixedUpdate(FixedDeltaSeconds);
}

void FGameplaySessionSystem::OnUpdate(FScene& InScene, double DeltaSeconds)
{
	(void)InScene;
	World->Update(DeltaSeconds);
}

void FGameplaySessionSystem::OnPausedUpdate(FScene& InScene, double DeltaSeconds)
{
	(void)InScene;
	World->UpdatePaused(DeltaSeconds);
}
