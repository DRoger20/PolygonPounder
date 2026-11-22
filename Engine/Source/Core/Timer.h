#pragma once

#include "Core/CoreTypes.h"

/**
 * Converts variable frame times into a whole number of fixed simulation steps (the "fix your timestep" pattern).
 * Large frame hitches are clamped so the simulation can never spiral into an ever growing backlog.
 */
class FFixedTimestepClock
{
public:
	explicit FFixedTimestepClock(double InFixedDeltaSeconds = 1.0 / 60.0, int32 InMaxStepsPerFrame = 8);

	/** Adds FrameDeltaSeconds and returns how many fixed steps should run this frame. */
	int32 Advance(double FrameDeltaSeconds);

	double GetFixedDelta() const { return FixedDeltaSeconds; }

	/** Fraction (0..1) of a fixed step left in the accumulator, for render interpolation. */
	double GetAlpha() const { return Accumulator / FixedDeltaSeconds; }

	void Reset() { Accumulator = 0.0; }

private:
	double FixedDeltaSeconds;
	int32 MaxStepsPerFrame;
	double Accumulator = 0.0;
};
