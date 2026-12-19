#include "Runtime/Game.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AssetManager.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Reflection.h"
#include "Core/SceneSerializer.h"
#include "Core/System.h"
#include "Gameplay/GameModule.h"
#include "Gameplay/GameplayHost.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Graphics/RendererAssets.h"
#include "Runtime/GameSystems.h"

#if PP_RUNTIME_WITH_AUDIO
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif
#if PP_RUNTIME_WITH_SCRIPTING
#include "Scripting/ScriptHost.h"
#endif

#include <string>
#include <utility>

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
	// Loaded from where it is: nothing compiles it while the game runs.
	FGameplayHost Gameplay{false};
	FScene Scene;
#if PP_RUNTIME_WITH_SCRIPTING
	std::unique_ptr<FScriptHost> Scripts;
#endif
	FEngineLoop Loop;
	bool bScripting = false;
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
	FScriptHost* Scripts = nullptr;
	if (!State.Project.ScriptAssemblies.empty())
	{
#if PP_RUNTIME_WITH_SCRIPTING
		FScriptHostDesc ScriptDesc;
		ScriptDesc.EngineAssemblyDirectory = Desc.EngineAssemblyDirectory;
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

	const FSceneLoadResult Scene =
		FSceneSerializer(State.Types, State.Assets.get())
			.LoadFromFile(State.Scene, Desc.ProjectRoot / PathFromUtf8(State.Project.StartScene));
	for (const std::string& Warning : Scene.Warnings)
	{
		PP_LOG(Game, Warning, "%s: %s", State.Project.StartScene.c_str(), Warning.c_str());
	}
	if (!Scene.bSuccess)
	{
		PP_LOG(
			Game, Error, "Cannot load the start scene %s: %s", State.Project.StartScene.c_str(), Scene.Error.c_str());
		return nullptr;
	}
	FGameSessionDesc Session;
	Session.Types = &State.Types;
	Session.Assets = State.Assets.get();
	Session.Renderer = State.Renderer.get();
	Session.Animations = &State.Animations;
	Session.Input = Desc.Input;
	Session.Audio = Audio;
	Session.Gameplay = &State.Gameplay;
	Session.GameMode = State.Project.GameMode;
	Session.PlayerInput = State.Project.Input;
	Session.Scripts = Scripts;
	AddGameSessionSystems(State.Scene, State.Loop, Session);
	return Game;
}

void FGame::Update(double DeltaSeconds)
{
	Impl->Loop.Tick(Impl->Scene, DeltaSeconds);
}

bool FGame::Render(nvrhi::ITexture* Target)
{
	return Impl->Renderer->Render(Impl->Scene, Target);
}

const FProject& FGame::GetProject() const
{
	return Impl->Project;
}

FScene& FGame::GetScene()
{
	return Impl->Scene;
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
