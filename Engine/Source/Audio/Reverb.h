#pragma once

#include "Core/CoreTypes.h"

#include <array>
#include <vector>

/** How a room answers the sounds in it. */
struct FReverbSettings
{
	/** How loud the room is next to the sounds themselves, 1 being about as loud; 0 is no room. */
	float Volume = 0.0f;
	/** Seconds until it has become 60 dB quieter. */
	float DecayTime = 1.5f;
	/** How much faster high tones fade, from 0, as between tiles, to 1, as among curtains. */
	float Damping = 0.5f;
};

/**
 * The echoes of a room: eight delay lines that feed each other (a feedback delay network), so that echoes become too
 * many to be told apart, and fade. The left input and output have the even lines, the right ones the odd lines. Volume
 * does not depend on the decay time.
 */
class FReverb
{
public:
	explicit FReverb(uint32 SampleRate);

	/**
	 * Adds the echoes of NumFrames frames to OutInterleaved. In is nullptr for silence. Settings are reached within the
	 * call, without clicks; a few milliseconds at a time sound best. Of more than two channels, the first two have
	 * them.
	 */
	void Process(const float* InInterleaved,
				 float* OutInterleaved,
				 uint32 NumFrames,
				 uint32 NumChannels,
				 const FReverbSettings& Settings);

	/** Forgets all echoes. */
	void Clear();

	/** Nothing sounds in the room any more, so Process with silence costs nothing. */
	bool IsSilent() const { return bSilent; }

private:
	static constexpr size_t NumLines = 8;
	static constexpr size_t NumDiffusers = 2;

	struct FDelay
	{
		std::vector<float> Samples;
		size_t Position = 0;
	};

	/** Blurs a sound without colouring it (an all-pass filter). */
	static float Diffuse(FDelay& Delay, float Sample);

	float Rate = 0.0f;
	std::array<FDelay, NumLines> Lines;
	/** What is left of high tones in each line. */
	std::array<float, NumLines> LowPass{};
	/** Those of the left and of the right input. */
	std::array<std::array<FDelay, NumDiffusers>, 2> Diffusers;
	float Volume = 0.0f;
	bool bSilent = true;
};
