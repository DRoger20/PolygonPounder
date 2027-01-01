#include "Audio/Reverb.h"

#include <algorithm>
#include <cmath>

namespace
{
/** Lengths without common factors, or echoes would come at the same time. */
constexpr float LineSeconds[] = {0.0297f, 0.0353f, 0.0411f, 0.0437f, 0.0479f, 0.0533f, 0.0599f, 0.0673f};
constexpr float DiffuserSeconds[] = {0.0051f, 0.0017f};
constexpr float Diffusion = 0.6f;
constexpr float MinDecayTime = 0.05f;
constexpr float MaxDecayTime = 30.0f;
/** What is left of a sample in the low pass at full damping. */
constexpr float MaxDamping = 0.85f;
/** -120 dB. */
constexpr float SilentLevel = 1e-6f;
} // namespace

FReverb::FReverb(uint32 SampleRate) : Rate(static_cast<float>(SampleRate))
{
	const auto Resize = [this](FDelay& Delay, float Seconds)
	{
		// Odd numbers of samples have fewer factors in common.
		Delay.Samples.resize(static_cast<size_t>(Seconds * Rate) | 1u);
	};
	for (size_t Line = 0; Line < NumLines; ++Line)
	{
		Resize(Lines[Line], LineSeconds[Line]);
	}
	for (std::array<FDelay, NumDiffusers>& Side : Diffusers)
	{
		for (size_t Index = 0; Index < NumDiffusers; ++Index)
		{
			Resize(Side[Index], DiffuserSeconds[Index]);
		}
	}
}

void FReverb::Clear()
{
	const auto Empty = [](FDelay& Delay) { std::fill(Delay.Samples.begin(), Delay.Samples.end(), 0.0f); };
	std::for_each(Lines.begin(), Lines.end(), Empty);
	for (std::array<FDelay, NumDiffusers>& Side : Diffusers)
	{
		std::for_each(Side.begin(), Side.end(), Empty);
	}
	LowPass.fill(0.0f);
	bSilent = true;
}

float FReverb::Diffuse(FDelay& Delay, float Sample)
{
	float& Stored = Delay.Samples[Delay.Position];
	const float Delayed = Stored;
	const float Input = Sample + Delayed * Diffusion;
	Stored = Input;
	Delay.Position = (Delay.Position + 1) % Delay.Samples.size();
	return Delayed - Input * Diffusion;
}

void FReverb::Process(const float* InInterleaved,
					  float* OutInterleaved,
					  uint32 NumFrames,
					  uint32 NumChannels,
					  const FReverbSettings& Settings)
{
	const float TargetVolume = std::max(Settings.Volume, 0.0f);
	if (TargetVolume == 0.0f && Volume == 0.0f)
	{
		// Nobody hears the room, and what sounded in it before must not be heard in the next one.
		if (!bSilent)
		{
			Clear();
		}
		return;
	}
	if (NumFrames == 0 || NumChannels == 0 || (InInterleaved == nullptr && bSilent))
	{
		Volume = NumFrames == 0 ? Volume : TargetVolume;
		return;
	}
	bSilent = false;

	const float DecayTime = std::clamp(Settings.DecayTime, MinDecayTime, MaxDecayTime);
	std::array<float, NumLines> Gains{};
	float Energy = 0.0f;
	for (size_t Line = 0; Line < NumLines; ++Line)
	{
		const float Seconds = static_cast<float>(Lines[Line].Samples.size()) / Rate;
		Gains[Line] = std::pow(10.0f, -3.0f * Seconds / DecayTime);
		Energy += Gains[Line] * Gains[Line] / static_cast<float>(NumLines);
	}
	// What comes in makes up for what gets lost, however long that takes.
	const float InputGain = 0.5f * std::sqrt(1.0f - Energy);
	const float Kept = std::clamp(Settings.Damping, 0.0f, 1.0f) * MaxDamping;
	const float VolumeStep = (TargetVolume - Volume) / static_cast<float>(NumFrames);

	float Loudest = 0.0f;
	for (uint32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		std::array<float, 2> Input{};
		if (InInterleaved != nullptr)
		{
			const float* const In = InInterleaved + static_cast<size_t>(Frame) * NumChannels;
			Input = {In[0], NumChannels > 1 ? In[1] : In[0]};
		}
		for (size_t Side = 0; Side < 2; ++Side)
		{
			for (FDelay& Diffuser : Diffusers[Side])
			{
				Input[Side] = Diffuse(Diffuser, Input[Side]);
			}
			Input[Side] *= InputGain;
		}

		std::array<float, 2> Output{};
		std::array<float, NumLines> Echoes;
		float Sum = 0.0f;
		for (size_t Line = 0; Line < NumLines; ++Line)
		{
			const float Echo = Lines[Line].Samples[Lines[Line].Position];
			Loudest = std::max(Loudest, std::abs(Echo));
			// Signs that differ keep what is the same in all lines from adding up.
			Output[Line % 2] += (Line % 4) < 2 ? Echo : -Echo;
			LowPass[Line] = Echo + (LowPass[Line] - Echo) * Kept;
			Echoes[Line] = LowPass[Line] * Gains[Line];
			Sum += Echoes[Line];
		}
		for (size_t Line = 0; Line < NumLines; ++Line)
		{
			// A mirroring (a Householder matrix), which spreads each line over all without adding energy.
			FDelay& Delay = Lines[Line];
			Delay.Samples[Delay.Position] =
				Input[Line % 2] + Echoes[Line] - Sum * (2.0f / static_cast<float>(NumLines));
			Delay.Position = (Delay.Position + 1) % Delay.Samples.size();
		}

		Volume += VolumeStep;
		float* const Out = OutInterleaved + static_cast<size_t>(Frame) * NumChannels;
		if (NumChannels > 1)
		{
			Out[0] += Output[0] * Volume;
			Out[1] += Output[1] * Volume;
		}
		else
		{
			Out[0] += (Output[0] + Output[1]) * 0.5f * Volume;
		}
	}
	Volume = TargetVolume;

	if (InInterleaved == nullptr && Loudest < SilentLevel)
	{
		Clear();
	}
}
