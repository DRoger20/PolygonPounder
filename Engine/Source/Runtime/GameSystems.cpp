#include "Runtime/GameSystems.h"

#include "Core/Animation.h"
#include "Core/AudioTypes.h"
#include "Core/LevelLoader.h"
#include "Core/LevelStreaming.h"
#include "Core/NavigationTypes.h"
#include "Core/Particles.h"
#include "Core/PhysicsTypes.h"
#include "Gameplay/GameplayHost.h"
#include "Graphics/Renderer.h"
#include "Runtime/GameInput.h"

#if PP_RUNTIME_WITH_PHYSICS
#include "Physics/PhysicsWorld.h"
#endif
#if PP_RUNTIME_WITH_NAVIGATION
#include "Navigation/NavigationSystem.h"
#include "Physics/ColliderSurfaces.h"
#endif
#if PP_RUNTIME_WITH_AUDIO
#include "Audio/AudioEngine.h"
#endif
#if PP_RUNTIME_WITH_SCRIPTING
#include "Scripting/ScriptHost.h"
#endif

#include <algorithm>
#include <memory>
#include <thread>
#include <utility>

namespace
{
/** Where physics and the nav mesh find the meshes of colliders. */
FMeshGeometrySource MakeGeometrySource(const FRenderer* Renderer)
{
	if (Renderer == nullptr)
	{
		return {};
	}
	return [Renderer](uint32 MeshId) { return Renderer->GetMeshGeometry(MeshId); };
}

/** Where they find the ground of landscapes. */
FLandscapeSource MakeLandscapeSource(const FRenderer* Renderer)
{
	return Renderer != nullptr ? Renderer->GetLandscapes().GetSource() : FLandscapeSource{};
}

#if PP_RUNTIME_WITH_AUDIO
/** Updates an audio engine that outlives the session, resetting it when the session starts and when it ends. */
class FSessionAudioSystem final : public FSystem
{
public:
	explicit FSessionAudioSystem(FAudioEngine& InEngine) : Engine(InEngine) { Engine.Reset(); }
	~FSessionAudioSystem() override { Engine.Reset(); }

	FSessionAudioSystem(const FSessionAudioSystem&) = delete;
	FSessionAudioSystem& operator=(const FSessionAudioSystem&) = delete;

	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Engine.Update(Scene, DeltaSeconds); }
	void OnPausedUpdate(FScene& Scene, double DeltaSeconds) override { Engine.Update(Scene, DeltaSeconds, true); }

private:
	FAudioEngine& Engine;
};
#endif
} // namespace

void ApplyRenderingSettings(FRenderer& Renderer, const FProjectRendering& Settings)
{
	Renderer.SetAntiAliasing(static_cast<uint32>(Settings.AntiAliasing));
	const uint32 ShadowMapSize = static_cast<uint32>(Settings.ShadowMapSize);
	if (ShadowMapSize != Renderer.GetShadowMapSize())
	{
		// A failure is logged, and leaves the shadow maps it has.
		Renderer.SetShadowMapSize(ShadowMapSize);
	}
}

std::unique_ptr<INavigationSystem> MakeNavigationSystem(const FRenderer* Renderer)
{
#if PP_RUNTIME_WITH_NAVIGATION
	FNavigationDesc Desc;
	Desc.Surfaces = MakeColliderSurfaceSource(MakeGeometrySource(Renderer));
	Desc.Landscapes = MakeLandscapeSource(Renderer);
	Desc.NumWorkerThreads = std::max(std::thread::hardware_concurrency(), 2u) - 1;
	return std::make_unique<FNavigationSystem>(std::move(Desc));
#else
	(void)Renderer;
	return nullptr;
#endif
}

std::unique_ptr<IPhysicsWorld> MakePhysicsWorld(const FRenderer* Renderer)
{
#if PP_RUNTIME_WITH_PHYSICS
	FPhysicsWorldDesc Desc;
	Desc.Meshes = MakeGeometrySource(Renderer);
	Desc.Landscapes = MakeLandscapeSource(Renderer);
	return FPhysicsWorld::Create(Desc);
#else
	(void)Renderer;
	return nullptr;
#endif
}

void AddGameSessionSystems(FScene& Scene, FEngineLoop& Loop, const FGameSessionDesc& Desc)
{
	if (Desc.Levels != nullptr && Desc.Types != nullptr && Desc.Assets != nullptr)
	{
		Loop.AddSystem(std::make_unique<FLevelStreamingSystem>(*Desc.Types, *Desc.Assets, *Desc.Levels));
	}
	IPhysicsWorld* Physics = nullptr;
	IAudioEngine* AudioEngine = nullptr;
#if PP_RUNTIME_WITH_PHYSICS
	FPhysicsWorldDesc PhysicsDesc;
	PhysicsDesc.Meshes = MakeGeometrySource(Desc.Renderer);
	PhysicsDesc.Landscapes = MakeLandscapeSource(Desc.Renderer);
	if (std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create(PhysicsDesc))
	{
		Physics = World.get();
		Loop.AddSystem(std::make_unique<FPhysicsSystem>(std::move(World)));
	}
#endif
#if PP_RUNTIME_WITH_NAVIGATION
	auto NavigationSystem = std::make_unique<FNavigationUpdateSystem>(MakeNavigationSystem(Desc.Renderer));
	INavigationSystem* const Navigation = &NavigationSystem->GetNavigation();
	Loop.AddSystem(std::move(NavigationSystem));
#else
	INavigationSystem* const Navigation = nullptr;
#endif
#if PP_RUNTIME_WITH_AUDIO
	if (Desc.Audio != nullptr)
	{
		AudioEngine = Desc.Audio;
		Loop.AddSystem(std::make_unique<FSessionAudioSystem>(*Desc.Audio));
	}
#endif
	const FInputState* Input = nullptr;
	const FWidgetInput* WidgetInput = nullptr;
	if (Desc.Input != nullptr)
	{
		auto GameInput = std::make_unique<FGameInputSystem>(*Desc.Input, Loop);
		Input = &GameInput->GetInput();
		WidgetInput = &GameInput->GetWidgetInput();
		Loop.AddSystem(std::move(GameInput));
	}
	const FLandscapeLibrary* const Landscapes = Desc.Renderer != nullptr ? &Desc.Renderer->GetLandscapes() : nullptr;
	if (Desc.Gameplay != nullptr)
	{
		FGameplaySessionDesc GameplayDesc;
		GameplayDesc.Types = Desc.Types;
		GameplayDesc.Assets = Desc.Assets;
		GameplayDesc.Physics = Physics;
		GameplayDesc.Navigation = Navigation;
		GameplayDesc.Landscapes = Landscapes;
		GameplayDesc.Audio = AudioEngine;
		GameplayDesc.Input = Input;
		GameplayDesc.WidgetInput = WidgetInput;
		GameplayDesc.SaveGames = Desc.SaveGames;
		GameplayDesc.Loop = &Loop;
		GameplayDesc.GameInstance = Desc.GameInstance;
		GameplayDesc.Levels = Desc.Levels;
		// A loading scene needs no player.
		const bool bIsLoadingScene = Desc.Levels != nullptr && !Loop.GetScenePath().empty() &&
									 Loop.GetScenePath() == Desc.Levels->GetLoadingScene();
		GameplayDesc.GameMode = bIsLoadingScene ? std::string() : Desc.GameMode;
		GameplayDesc.PlayerInput = Desc.PlayerInput;
		Loop.AddSystem(std::make_unique<FGameplaySessionSystem>(*Desc.Gameplay, Scene, GameplayDesc));
	}
#if PP_RUNTIME_WITH_SCRIPTING
	if (Desc.Scripts != nullptr)
	{
		FScriptSessionDesc ScriptDesc;
		ScriptDesc.Physics = Physics;
		ScriptDesc.Navigation = Navigation;
		ScriptDesc.Landscapes = Landscapes;
		ScriptDesc.Audio = AudioEngine;
		ScriptDesc.Input = Input;
		ScriptDesc.WidgetInput = WidgetInput;
		ScriptDesc.SaveGames = Desc.SaveGames;
		ScriptDesc.Loop = &Loop;
		ScriptDesc.Levels = Desc.Levels;
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Desc.Scripts, Scene, ScriptDesc));
	}
#endif
	if (Desc.Animations != nullptr)
	{
		Loop.AddSystem(std::make_unique<FAnimationSystem>(*Desc.Animations));
	}
	Loop.AddSystem(std::make_unique<FParticleUpdateSystem>(Scene, Physics));
}
