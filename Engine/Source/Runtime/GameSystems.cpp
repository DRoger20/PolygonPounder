#include "Runtime/GameSystems.h"

#include "Core/AudioTypes.h"
#include "Core/PhysicsTypes.h"
#include "Gameplay/GameplayHost.h"
#include "Graphics/Renderer.h"

#if PP_RUNTIME_WITH_PHYSICS
#include "Physics/PhysicsWorld.h"
#endif
#if PP_RUNTIME_WITH_AUDIO
#include "Audio/AudioEngine.h"
#endif
#if PP_RUNTIME_WITH_SCRIPTING
#include "Scripting/ScriptHost.h"
#endif

#include <memory>

namespace
{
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

private:
	FAudioEngine& Engine;
};
#endif
} // namespace

void AddGameSessionSystems(FScene& Scene, FEngineLoop& Loop, const FGameSessionDesc& Desc)
{
	IPhysicsWorld* Physics = nullptr;
	IAudioEngine* AudioEngine = nullptr;
#if PP_RUNTIME_WITH_PHYSICS
	FPhysicsWorldDesc PhysicsDesc;
	if (Desc.Renderer != nullptr)
	{
		PhysicsDesc.Meshes = [Renderer = Desc.Renderer](uint32 MeshId) { return Renderer->GetMeshGeometry(MeshId); };
	}
	if (std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create(PhysicsDesc))
	{
		Physics = World.get();
		Loop.AddSystem(std::make_unique<FPhysicsSystem>(std::move(World)));
	}
#endif
#if PP_RUNTIME_WITH_AUDIO
	if (Desc.Audio != nullptr)
	{
		AudioEngine = Desc.Audio;
		Loop.AddSystem(std::make_unique<FSessionAudioSystem>(*Desc.Audio));
	}
#endif
	if (Desc.Gameplay != nullptr)
	{
		FGameplaySessionDesc GameplayDesc;
		GameplayDesc.Types = Desc.Types;
		GameplayDesc.Assets = Desc.Assets;
		GameplayDesc.Physics = Physics;
		GameplayDesc.Audio = AudioEngine;
		GameplayDesc.Input = Desc.Input;
		GameplayDesc.Loop = &Loop;
		GameplayDesc.GameMode = Desc.GameMode;
		GameplayDesc.PlayerInput = Desc.PlayerInput;
		Loop.AddSystem(std::make_unique<FGameplaySessionSystem>(*Desc.Gameplay, Scene, GameplayDesc));
	}
#if PP_RUNTIME_WITH_SCRIPTING
	if (Desc.Scripts != nullptr)
	{
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Desc.Scripts, Scene, Physics, AudioEngine, &Loop));
	}
#endif
}
