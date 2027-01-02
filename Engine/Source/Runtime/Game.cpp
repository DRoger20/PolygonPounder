#include "Runtime/Game.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AssetManager.h"
#include "Core/EngineTypes.h"
#include "Core/LevelLoader.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/ProjectScene.h"
#include "Core/Reflection.h"
#include "Core/SaveGameStore.h"
#include "Core/System.h"
#include "Gameplay/GameModule.h"
#include "Gameplay/GameplayHost.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Graphics/RendererAssets.h"
#include "Platform/UserFolders.h"
#include "Runtime/GameSystems.h"

#if PP_RUNTIME_WITH_AUDIO
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif
#if PP_RUNTIME_WITH_SCRIPTING
#include "Scripting/ScriptHost.h"
#endif

#include <optional>
#include <string>
#include <utility>

namespace
{
std::filesystem::path FindSaveFolder(const FGameDesc& Desc, const std::string& ProjectName)
{
	if (!Desc.SaveFolder.empty())
	{
		return Desc.SaveFolder;
	}
	std::filesystem::path Folder = GetUserDataFolder();
	if (Folder.empty())
	{
		PP_LOG(Game, Warning, "The system has no folder for the user's files: games are saved in the game's own");
		Folder = Desc.ProjectRoot;
	}
	else
	{
		Folder /= PathFromUtf8(MakeFolderName(ProjectName));
	}
	return MakeSaveGamesPath(Folder);
}
} // namespace

/** Members are destroyed in reverse order: the loop (and with it the end of the game's code) first, the types last. */
struct FGame::FImpl
{
	FProject Project;
	FTypeRegistry Types;
	std::unique_ptr<FRenderer> Renderer;
	FAnimationLibrary Animations;
#if PP_RUNTIME_WITH_AUDIO
	std::unique_ptr<FAudioEngine> Audio;
#endif
	std::unique_ptr<FAssetManager> Assets;
	/** Before all that its threads read for. */
	std::unique_ptr<FLevelLoader> Levels;
	std::optional<FSaveGameStore> SaveGames;
	// Loaded from where it is: nothing compiles it while the game runs.
	FGameplayHost Gameplay{false};
	FScene Scene;
#if PP_RUNTIME_WITH_SCRIPTING
	std::unique_ptr<FScriptHost> Scripts;
#endif
	/** What every scene plays with. */
	FGameSessionDesc Session;
	FEngineLoop Loop;
	/** How long the game has played, without pauses: what materials move with. */
	double Seconds = 0.0;
	bool bScripting = false;

	/** Loads a scene of the project and begins to play it, in place of the one that plays; false if it cannot be
	 * loaded, and then that one plays on. */
	bool PlayScene(const FLevelChange& Change)
	{
		FScene Next;
		Next.GetRegistry().InvalidateHandlesOf(Scene.GetRegistry());
		if (!LoadProjectScene(Next, Change, Types, *Assets, "Game"))
		{
			return false;
		}
		Loop.EndScene();
		Scene = std::move(Next);
		Loop.SetScenePath(Change.Path);
		AddGameSessionSystems(Scene, Loop, Session);
		return true;
	}
};

FGame::FGame() : Impl(std::make_unique<FImpl>()) {}

FGame::~FGame() = default;

std::unique_ptr<FGame> FGame::Create(FRenderDevice& Device, const FGameDesc& Desc)
{
	std::unique_ptr<FGame> Game(new FGame());
	FImpl& State = *Game->Impl;

	const std::filesystem::path ProjectFile = Desc.ProjectRoot / FProject::FileName;
	FProjectLoadResult Project = LoadProjectFile(ProjectFile);
	for (const std::string& Warning : Project.Warnings)
	{
		PP_LOG(Game, Warning, "%s: %s", FProject::FileName, Warning.c_str());
	}
	if (!Project.bSuccess)
	{
		PP_LOG(Game, Error, "Cannot read %s: %s", PathToUtf8(ProjectFile).c_str(), Project.Error.c_str());
		return nullptr;
	}
	State.Project = std::move(Project.Project);
	if (State.Project.StartScene.empty())
	{
		PP_LOG(Game, Error, "%s names no start scene (\"StartScene\")", PathToUtf8(ProjectFile).c_str());
		return nullptr;
	}

	RegisterEngineTypes(State.Types);
	State.Renderer = FRenderer::Create(Device);
	if (!State.Renderer)
	{
		return nullptr;
	}
	ApplyRenderingSettings(*State.Renderer, State.Project.Rendering);
	State.Assets = std::make_unique<FAssetManager>(Desc.ProjectRoot);
	RegisterRendererAssets(*State.Assets, *State.Renderer);
	RegisterAnimationAssets(*State.Assets, State.Animations);
	FAudioEngine* Audio = nullptr;
#if PP_RUNTIME_WITH_AUDIO
	FAudioEngineDesc AudioDesc;
	AudioDesc.bUseDevice = Desc.bAudible;
	State.Audio = FAudioEngine::Create(AudioDesc);
	if (State.Audio)
	{
		RegisterAudioAssets(*State.Assets, *State.Audio);
		Audio = State.Audio.get();
	}
#endif

	if (!State.Project.GameModule.empty())
	{
		// A failure is logged; entities then do without their C++ classes.
		State.Gameplay.LoadModule(Desc.ProjectRoot / GetGameModulePath(State.Project.GameModule));
	}
	State.Gameplay.LoadBlueprints(Desc.ProjectRoot, State.Types, *State.Assets);
	FScriptHost* Scripts = nullptr;
	if (!State.Project.ScriptAssemblies.empty())
	{
#if PP_RUNTIME_WITH_SCRIPTING
		FScriptHostDesc ScriptDesc;
		ScriptDesc.EngineAssemblyDirectory = Desc.EngineAssemblyDirectory;
		ScriptDesc.DotNetRoot = Desc.DotNetRoot;
		ScriptDesc.Types = &State.Types;
		ScriptDesc.Assets = State.Assets.get();
		State.Scripts = FScriptHost::Create(ScriptDesc);
		if (State.Scripts)
		{
			// Failures are logged; the scripts of the other assemblies still run.
			bool bLoaded = true;
			for (const std::string& Assembly : State.Project.ScriptAssemblies)
			{
				bLoaded = State.Scripts->LoadAssembly(Desc.ProjectRoot / PathFromUtf8(Assembly)) && bLoaded;
			}
			State.bScripting = bLoaded;
			Scripts = State.Scripts.get();
		}
#else
		PP_LOG(Game, Warning, "This player was built without C# scripting: the game's scripts will not run");
#endif
	}

	State.Levels = std::make_unique<FLevelLoader>(State.Types, *State.Assets);
	State.SaveGames.emplace(FindSaveFolder(Desc, State.Project.Name));
	FGameSessionDesc& Session = State.Session;
	Session.Types = &State.Types;
	Session.Assets = State.Assets.get();
	Session.Levels = State.Levels.get();
	Session.Renderer = State.Renderer.get();
	Session.Animations = &State.Animations;
	Session.Input = Desc.Input;
	Session.Audio = Audio;
	Session.Gameplay = &State.Gameplay;
	Session.SaveGames = &*State.SaveGames;
	Session.GameInstance = State.Project.GameInstance;
	Session.GameMode = State.Project.GameMode;
	Session.PlayerInput = State.Project.Input;
	Session.Scripts = Scripts;

	const std::string& StartScene = State.Project.StartScene;
	if (!State.Project.LoadingScene.empty() && State.Project.LoadingScene != StartScene &&
		State.PlayScene({State.Project.LoadingScene, std::nullopt}))
	{
		State.Levels->SetLoadingScene(State.Project.LoadingScene);
		// As if it had been asked for by the loading scene.
		return RequestProjectScene(State.Loop, *State.Assets, StartScene, "Game") ? std::move(Game) : nullptr;
	}
	FLevelChange Start{StartScene, std::nullopt};
	if (State.Levels->Preload(StartScene, "Game"))
	{
		State.Levels->Finish(StartScene);
		Start.Document = State.Levels->TakeDocument(StartScene);
	}
	return State.PlayScene(Start) ? std::move(Game) : nullptr;
}

void FGame::Update(double DeltaSeconds)
{
	// Before the frame rather than after it, so that no frame shows a scene in which nothing has begun yet.
	if (const std::optional<FLevelChange> Change = Impl->Levels->Update(Impl->Loop))
	{
		const bool bPlays = Impl->PlayScene(*Change);
		if (!bPlays && Impl->Loop.GetScenePath() == Impl->Levels->GetLoadingScene())
		{
			PP_LOG(Game, Error, "There is nothing to play after the loading scene, so the game ends");
			Impl->Loop.RequestQuit();
		}
	}
	Impl->Seconds += Impl->Loop.IsPaused() ? 0.0 : DeltaSeconds;
	Impl->Renderer->SetTime(Impl->Seconds);
	Impl->Loop.Tick(Impl->Scene, DeltaSeconds);
}

bool FGame::Render(nvrhi::ITexture* Target)
{
	return Impl->Renderer->Render(Impl->Scene, Target);
}

const FRenderer& FGame::GetRenderer() const
{
	return *Impl->Renderer;
}

const FProject& FGame::GetProject() const
{
	return Impl->Project;
}

FScene& FGame::GetScene()
{
	return Impl->Scene;
}

const std::string& FGame::GetScenePath() const
{
	return Impl->Loop.GetScenePath();
}

bool FGame::IsQuitRequested() const
{
	return Impl->Loop.IsQuitRequested();
}

bool FGame::WantsMouseCapture() const
{
	return Impl->Loop.WantsMouseCapture();
}

bool FGame::HasGameModule() const
{
	return Impl->Gameplay.IsModuleLoaded();
}

bool FGame::HasScripting() const
{
	return Impl->bScripting;
}
