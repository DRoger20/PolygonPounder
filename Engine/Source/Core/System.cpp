#include "Core/System.h"

#include "Core/Assert.h"
#include "Core/Scene.h"

#include <algorithm>

FEngineLoop::FEngineLoop(double InFixedDeltaSeconds, int32 InMaxStepsPerFrame)
	: Clock(InFixedDeltaSeconds, InMaxStepsPerFrame)
{
}

FEngineLoop::~FEngineLoop()
{
	DestroySystems();
}

void FEngineLoop::DestroySystems()
{
	while (!Systems.empty())
	{
		Systems.pop_back();
	}
}

void FEngineLoop::EndScene()
{
	// How long the first frame of the next scene is was measured before it was loaded, and loading is in the second.
	constexpr int32 NumFramesOfLoading = 2;
	bChangingScene = true;
	DestroySystems();
	bChangingScene = false;
	// Code that ends has no say in what comes next: that is decided.
	RequestedScene.reset();
	Clock.Reset();
	NumShortFrames = NumFramesOfLoading;
	bPaused = false;
	bWantsMouseCapture = false;
}

FSystem* FEngineLoop::AddSystem(std::unique_ptr<FSystem> System)
{
	PP_CHECKF(System != nullptr, "Cannot add a null system");
	Systems.push_back(std::move(System));
	return Systems.back().get();
}

bool FEngineLoop::RemoveSystem(const FSystem* System)
{
	const auto Found =
		std::find_if(Systems.begin(),
					 Systems.end(),
					 [System](const std::unique_ptr<FSystem>& Candidate) { return Candidate.get() == System; });
	if (Found == Systems.end())
	{
		return false;
	}
	Systems.erase(Found);
	return true;
}

void FEngineLoop::Tick(FScene& Scene, double FrameDeltaSeconds)
{
	// A system that pauses the game or lets it play on does so for whole frames.
	const bool bPausedFrame = bPaused;
	if (NumShortFrames > 0)
	{
		--NumShortFrames;
		FrameDeltaSeconds = std::min(FrameDeltaSeconds, Clock.GetFixedDelta());
	}
	for (const std::unique_ptr<FSystem>& System : Systems)
	{
		System->OnBeginFrame(Scene);
	}
	const int32 Steps = bPausedFrame ? 0 : Clock.Advance(FrameDeltaSeconds);
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		for (const std::unique_ptr<FSystem>& System : Systems)
		{
			System->OnFixedUpdate(Scene, Clock.GetFixedDelta());
		}
	}
	for (const std::unique_ptr<FSystem>& System : Systems)
	{
		const double DeltaSeconds = FrameDeltaSeconds < 0.0 ? 0.0 : FrameDeltaSeconds;
		if (bPausedFrame)
		{
			System->OnPausedUpdate(Scene, DeltaSeconds);
		}
		else
		{
			System->OnUpdate(Scene, DeltaSeconds);
		}
	}
	++FrameCount;
}
