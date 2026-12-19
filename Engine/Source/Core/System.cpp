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
	while (!Systems.empty())
	{
		Systems.pop_back();
	}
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
