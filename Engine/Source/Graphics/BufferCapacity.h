#pragma once

#include "Core/CoreTypes.h"

#include <algorithm>

/**
 * How many things a buffer is made for that has to hold NumNeeded, but never more than Max: some more than it needs, so
 * that it is not made anew each frame while a scene fills.
 */
inline uint32 GetBufferCapacity(uint32 NumNeeded, uint32 Max)
{
	uint32 Capacity = 256;
	while (Capacity < NumNeeded && Capacity < Max)
	{
		Capacity *= 2;
	}
	return std::min(Capacity, Max);
}
