#include "Core/Timer.h"

#include "Core/Assert.h"

FFixedTimestepClock::FFixedTimestepClock(double InFixedDeltaSeconds, int32 InMaxStepsPerFrame)
	: FixedDeltaSeconds(InFixedDeltaSeconds), MaxStepsPerFrame(InMaxStepsPerFrame)
{
	PP_CHECKF(FixedDeltaSeconds > 0.0, "Fixed delta must be positive");
	PP_CHECKF(MaxStepsPerFrame > 0, "Max steps per frame must be positive");
}

int32 FFixedTimestepClock::Advance(double FrameDeltaSeconds)
{
	if (FrameDeltaSeconds < 0.0)
	{
		FrameDeltaSeconds = 0.0;
	}
	Accumulator += FrameDeltaSeconds;

	int32 Steps = 0;
	while (Accumulator >= FixedDeltaSeconds && Steps < MaxStepsPerFrame)
	{
		Accumulator -= FixedDeltaSeconds;
		++Steps;
	}

	// Drop whatever could not be simulated this frame instead of carrying an unbounded backlog.
	if (Steps == MaxStepsPerFrame && Accumulator >= FixedDeltaSeconds)
	{
		Accumulator = 0.0;
	}
	return Steps;
}
