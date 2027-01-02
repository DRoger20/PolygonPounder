#include "Gameplay/GameplayHost.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/LevelLoader.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/ProjectScene.h"
#include "Gameplay/GameModule.h"

#include <string>
#include <utility>

namespace
{
/** Makes the game instance of the class the project names, or a plain one after logging why it cannot. */
std::unique_ptr<UGameInstance> MakeGameInstance(const FClassRegistry& Classes, const std::string& ClassName)
{
	const UClass* Class = ClassName.empty() ? UGameInstance::StaticClass() : Classes.Find(ClassName);
	if (Class == nullptr || Class->IsAbstract() || !Class->IsChildOf(UGameInstance::StaticClass()))
	{
		PP_LOG(Gameplay,
			   Warning,
			   "The game instance %s is %s: the game plays with a plain one",
			   ClassName.c_str(),
			   Class == nullptr ? "no class of the game"
								: (Class->IsAbstract() ? "an abstract class" : "no game instance (UGameInstance)"));
		Class = UGameInstance::StaticClass();
	}
	return std::unique_ptr<UGameInstance>(static_cast<UGameInstance*>(Class->CreateObject().release()));
}
} // namespace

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
	// Left over if a scene ended for another one that never played: it may be the old module's.
	GameInstance.reset();
	Blueprints.Unload(Classes);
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
	if (MakeBlueprints)
	{
		MakeBlueprints();
	}
	return true;
}

void FGameplayHost::LoadBlueprints(const std::filesystem::path& ProjectRoot,
								   const FTypeRegistry& Types,
								   FAssetManager& Assets)
{
	PP_CHECKF(World == nullptr, "Cannot replace the game's Blueprints while a world runs them");
	GameInstance.reset();
	Blueprints.Unload(Classes);
	MakeBlueprints = [this, ProjectRoot, &Types, &Assets]() { Blueprints.Load(ProjectRoot, Classes, &Types, &Assets); };
	MakeBlueprints();
}

FGameplaySessionSystem::FGameplaySessionSystem(FGameplayHost& InHost, FScene& InScene, const FGameplaySessionDesc& Desc)
	: Host(InHost), Scene(InScene)
{
	PP_CHECKF(Host.World == nullptr, "The game's code runs in one world at a time");
	if (!Host.GameInstance)
	{
		Host.GameInstance = MakeGameInstance(Host.Classes, Desc.GameInstance);
	}
	FWorldDesc WorldDesc;
	WorldDesc.Classes = &Host.Classes;
	WorldDesc.Physics = Desc.Physics;
	WorldDesc.Navigation = Desc.Navigation;
	WorldDesc.Landscapes = Desc.Landscapes;
	WorldDesc.Audio = Desc.Audio;
	WorldDesc.Input = Desc.Input;
	WorldDesc.WidgetInput = Desc.WidgetInput;
	WorldDesc.Assets = Desc.Assets;
	WorldDesc.SaveGames = Desc.SaveGames;
	WorldDesc.GameInstance = Host.GameInstance.get();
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
		WorldDesc.LevelPath = Desc.Loop->GetScenePath();
		WorldDesc.IsChangingLevel = [Loop = Desc.Loop]() { return Loop->IsChangingScene(); };
		if (Desc.Assets != nullptr)
		{
			WorldDesc.OpenLevel = [Loop = Desc.Loop, Assets = Desc.Assets](std::string_view Path)
			{ return RequestProjectScene(*Loop, *Assets, Path, "Gameplay"); };
			WorldDesc.RestartLevel = [Loop = Desc.Loop]() { return RequestSceneRestart(*Loop, "Gameplay"); };
		}
	}
	if (Desc.Levels != nullptr)
	{
		WorldDesc.PreloadLevel = [Levels = Desc.Levels](std::string_view Path)
		{ return Levels->Preload(Path, "Gameplay"); };
		WorldDesc.GetPreloadProgress = [Levels = Desc.Levels](std::string_view Path)
		{ return Levels->GetProgress(Path); };
		WorldDesc.GetLoadingProgress = [Levels = Desc.Levels]() { return Levels->GetOpeningProgress(); };
	}
	World = std::make_unique<UWorld>(Scene, std::move(WorldDesc));
	Host.World = World.get();
}

FGameplaySessionSystem::~FGameplaySessionSystem()
{
	const bool bGameEnds = !World->IsChangingLevel();
	World.reset();
	Host.World = nullptr;
	if (bGameEnds)
	{
		Host.GameInstance.reset();
	}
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
