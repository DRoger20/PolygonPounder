#include <doctest/doctest.h>

#include "Audio/Reverb.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr uint32 Rate = 48000;
constexpr uint32 BlockFrames = 480;

/** Steady noise, the same in every run, in both channels but not alike. */
std::vector<float> MakeNoise(uint32 NumFrames, uint32 NumChannels)
{
	std::vector<float> Samples(static_cast<size_t>(NumFrames) * NumChannels);
	uint32 State = 12345;
	for (float& Sample : Samples)
	{
		State = State * 1664525u + 1013904223u;
		Sample = (static_cast<float>(State >> 8) / 8388608.0f - 1.0f) * 0.5f;
	}
	return Samples;
}

/** What the room adds to a sound, in blocks as the mixer has them; without one, to silence. */
std::vector<float> Run(FReverb& Reverb,
					   const std::vector<float>* In,
					   uint32 NumFrames,
					   uint32 NumChannels,
					   const FReverbSettings& Settings)
{
	std::vector<float> Out(static_cast<size_t>(NumFrames) * NumChannels, 0.0f);
	for (uint32 Frame = 0; Frame < NumFrames; Frame += BlockFrames)
	{
		const size_t Offset = static_cast<size_t>(Frame) * NumChannels;
		Reverb.Process(In != nullptr ? In->data() + Offset : nullptr,
					   Out.data() + Offset,
					   std::min(BlockFrames, NumFrames - Frame),
					   NumChannels,
					   Settings);
	}
	return Out;
}

/** Mean loudness of a part of the samples, in decibels. */
double GetDecibels(const std::vector<float>& Samples, size_t First, size_t Count)
{
	double Energy = 0.0;
	for (size_t Index = First; Index < First + Count; ++Index)
	{
		Energy += static_cast<double>(Samples[Index]) * static_cast<double>(Samples[Index]);
	}
	return 10.0 * std::log10(Energy / static_cast<double>(Count) + 1e-30);
}
} // namespace

TEST_CASE("A room is as loud as the sound in it, and fades by 60 dB in its decay time")
{
	const std::vector<float> Noise = MakeNoise(Rate * 2, 2);
	const double NoiseLevel = GetDecibels(Noise, 0, Noise.size());
	for (const float DecayTime : {0.5f, 1.0f, 3.0f})
	{
		CAPTURE(DecayTime);
		FReverb Reverb(Rate);
		const FReverbSettings Settings{1.0f, DecayTime, 0.0f};
		const std::vector<float> Loud = Run(Reverb, &Noise, Rate * 2, 2, Settings);
		CHECK(std::abs(GetDecibels(Loud, Rate * 3, Rate) - NoiseLevel) < 3.0);

		// Half of the decay time later, it is 30 dB quieter.
		const std::vector<float> Tail = Run(Reverb, nullptr, Rate * 2, 2, Settings);
		const size_t Window = Rate / 10;
		const size_t Half = static_cast<size_t>(DecayTime * 0.5f * static_cast<float>(Rate)) * 2;
		const double Faded = GetDecibels(Tail, 0, Window) - GetDecibels(Tail, Half, Window);
		CHECK(Faded > 27.0);
		CHECK(Faded < 33.0);
	}
}

TEST_CASE("Damping takes high tones from a room, not low ones")
{
	const auto GetTail = [](float Frequency, float Damping)
	{
		std::vector<float> Tone(Rate * 2);
		for (size_t Frame = 0; Frame < Rate; ++Frame)
		{
			Tone[Frame * 2] = Tone[Frame * 2 + 1] =
				std::sin(static_cast<float>(Frame) * Frequency * 6.2831853f / static_cast<float>(Rate)) * 0.5f;
		}
		FReverb Reverb(Rate);
		const FReverbSettings Settings{1.0f, 1.5f, Damping};
		Run(Reverb, &Tone, Rate, 2, Settings);
		return GetDecibels(Run(Reverb, nullptr, Rate / 2, 2, Settings), Rate / 2, Rate / 2);
	};
	CHECK(GetTail(8000.0f, 0.0f) - GetTail(8000.0f, 1.0f) > 30.0);
	CHECK(std::abs(GetTail(100.0f, 0.0f) - GetTail(100.0f, 1.0f)) < 6.0);
}

TEST_CASE("A room falls silent, forgets, and costs nothing then")
{
	FReverb Reverb(Rate);
	CHECK(Reverb.IsSilent());
	const FReverbSettings Settings{0.5f, 0.3f, 0.5f};
	const std::vector<float> Nothing = Run(Reverb, nullptr, BlockFrames, 2, Settings);
	CHECK(Reverb.IsSilent());
	CHECK(std::all_of(Nothing.begin(), Nothing.end(), [](float Sample) { return Sample == 0.0f; }));

	const std::vector<float> Noise = MakeNoise(Rate / 2, 2);
	Run(Reverb, &Noise, Rate / 2, 2, Settings);
	CHECK_FALSE(Reverb.IsSilent());
	Run(Reverb, nullptr, Rate, 2, Settings);
	CHECK(Reverb.IsSilent());

	Run(Reverb, &Noise, Rate / 2, 2, Settings);
	Reverb.Clear();
	CHECK(Reverb.IsSilent());
	const std::vector<float> Cleared = Run(Reverb, nullptr, Rate / 10, 2, Settings);
	CHECK(GetDecibels(Cleared, 0, Cleared.size()) < -200.0);

	// Where there is no room, it is not heard later either.
	Run(Reverb, &Noise, Rate / 2, 2, Settings);
	const std::vector<float> Left = Run(Reverb, &Noise, BlockFrames * 2, 2, FReverbSettings{});
	CHECK(GetDecibels(Left, 0, BlockFrames) > -60.0);
	CHECK(GetDecibels(Left, BlockFrames * 2, BlockFrames * 2) < -200.0);
	CHECK(Reverb.IsSilent());
}

TEST_CASE("Rooms have sounds of one channel and of six, and bear settings that make no sense")
{
	for (const uint32 NumChannels : {1u, 6u})
	{
		CAPTURE(NumChannels);
		FReverb Reverb(Rate);
		const std::vector<float> Noise = MakeNoise(Rate / 2, NumChannels);
		const std::vector<float> Out = Run(Reverb, &Noise, Rate / 2, NumChannels, FReverbSettings{1.0f, 1.0f, 0.5f});
		for (uint32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			float Loudest = 0.0f;
			for (size_t Index = Channel; Index < Out.size(); Index += NumChannels)
			{
				Loudest = std::max(Loudest, std::abs(Out[Index]));
			}
			CHECK((Loudest > 0.05f) == (Channel < 2));
		}
	}
	FReverb Reverb(Rate);
	const std::vector<float> Noise = MakeNoise(Rate, 2);
	for (const FReverbSettings& Settings : {FReverbSettings{1.0f, -5.0f, -3.0f}, FReverbSettings{1.0f, 1e9f, 50.0f}})
	{
		const std::vector<float> Out = Run(Reverb, &Noise, Rate, 2, Settings);
		CHECK(std::all_of(Out.begin(), Out.end(), [](float Sample) { return std::abs(Sample) < 20.0f; }));
	}
}
