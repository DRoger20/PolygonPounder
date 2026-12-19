#include "Audio/AudioEngine.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
constexpr uint32 ManualSampleRate = 48000;
constexpr uint32 ManualNumChannels = 2;
/** Frames mixed per miniaudio call when Silent mode consumes audio. */
constexpr uint32 SilentChunkFrames = 1024;
/** Smallest pitch passed to miniaudio; zero or negative rates are meaningless. */
constexpr float MinPitch = 0.01f;
/** Smallest MinDistance passed to miniaudio, avoiding a division by zero in the attenuation curves. */
constexpr float MinAttenuationDistance = 0.001f;

struct FSoundData
{
	std::vector<float> Samples;
	uint32 NumChannels = 0;
	uint32 SampleRate = 0;
	uint64 NumFrames = 0;
	std::string Name;
};

/** One playing sound. Heap allocated because miniaudio keeps pointers to both members. */
struct FVoice
{
	ma_audio_buffer_ref Buffer{};
	ma_sound Sound{};
	FSoundId SoundId = InvalidSoundId;
	/** NullEntity for one-shots. */
	FEntity Owner = NullEntity;
	/** Paused with SetPaused. */
	bool bPaused = false;
	/** It goes on while the game is paused. */
	bool bPlayWhenPaused = false;
	/** miniaudio plays it: it is not paused, and neither is the game, unless it plays then. */
	bool bRunning = false;
};

/**
 * miniaudio's own "none" model also turns off panning, so EAudioAttenuation::None is expressed as the inverse curve
 * with zero rolloff instead (constant gain), which keeps the sound positioned.
 */
ma_attenuation_model ToMiniaudio(EAudioAttenuation Attenuation)
{
	switch (Attenuation)
	{
		case EAudioAttenuation::None:
		case EAudioAttenuation::Inverse:
			return ma_attenuation_model_inverse;
		case EAudioAttenuation::Linear:
			return ma_attenuation_model_linear;
		case EAudioAttenuation::Exponential:
			return ma_attenuation_model_exponential;
	}
	return ma_attenuation_model_inverse;
}

glm::vec3 GetWorldPosition(const FScene& Scene, FEntity Entity)
{
	return glm::vec3(Scene.GetWorldMatrix(Entity)[3]);
}

/** Applies every FAudioSourceComponent setting to a voice. Out of range values are clamped. */
void ApplySourceSettings(FVoice& Voice, const FAudioSourceComponent& Source, const glm::vec3& Position)
{
	ma_sound* Sound = &Voice.Sound;
	Voice.bPlayWhenPaused = Source.bPlayWhenPaused;
	ma_sound_set_volume(Sound, std::max(Source.Volume, 0.0f));
	ma_sound_set_pitch(Sound, std::max(Source.Pitch, MinPitch));
	ma_sound_set_looping(Sound, Source.bLoop ? MA_TRUE : MA_FALSE);
	ma_sound_set_spatialization_enabled(Sound, Source.bSpatial ? MA_TRUE : MA_FALSE);
	ma_sound_set_attenuation_model(Sound, ToMiniaudio(Source.Attenuation));
	const float MinDistance = std::max(Source.MinDistance, MinAttenuationDistance);
	ma_sound_set_min_distance(Sound, MinDistance);
	ma_sound_set_max_distance(Sound, std::max(Source.MaxDistance, MinDistance));
	const bool bAttenuated = Source.Attenuation != EAudioAttenuation::None;
	ma_sound_set_rolloff(Sound, bAttenuated ? std::max(Source.Rolloff, 0.0f) : 0.0f);
	ma_sound_set_position(Sound, Position.x, Position.y, Position.z);
}
} // namespace

struct FAudioEngine::FImpl
{
	ma_engine Engine{};
	bool bEngineInitialized = false;
	EAudioOutputMode Mode = EAudioOutputMode::Manual;
	uint32 MaxVoices = 0;

	std::unordered_map<FSoundId, FSoundData> Sounds;
	FSoundId NextSoundId = 0;

	std::vector<std::unique_ptr<FVoice>> Voices;
	std::unordered_map<FEntity, FVoice*> EntityVoices;
	/** Sources that have already had their chance to play on start. */
	std::unordered_set<FEntity> SeenSources;
	bool bVoiceLimitWarned = false;
	/** As of the latest update. */
	bool bGamePaused = false;

	std::vector<float> SilentScratch;
	double SilentFrameRemainder = 0.0;

	~FImpl()
	{
		DestroyAllVoices();
		if (bEngineInitialized)
		{
			ma_engine_uninit(&Engine);
		}
	}

	/** Creates (but does not start) a voice for the sound, or returns nullptr if it cannot. */
	FVoice* CreateVoice(FSoundId SoundId, FEntity Owner)
	{
		const auto Found = Sounds.find(SoundId);
		if (Found == Sounds.end())
		{
			return nullptr;
		}
		if (Voices.size() >= MaxVoices)
		{
			if (!bVoiceLimitWarned)
			{
				PP_LOG(Audio,
					   Warning,
					   "All %u voices are busy; sound '%s' was not played",
					   MaxVoices,
					   Found->second.Name.c_str());
				bVoiceLimitWarned = true;
			}
			return nullptr;
		}

		const FSoundData& Data = Found->second;
		auto Voice = std::make_unique<FVoice>();
		Voice->SoundId = SoundId;
		Voice->Owner = Owner;
		if (ma_audio_buffer_ref_init(
				ma_format_f32, Data.NumChannels, Data.Samples.data(), Data.NumFrames, &Voice->Buffer) != MA_SUCCESS)
		{
			PP_LOG(Audio, Error, "Cannot create a playback buffer for sound '%s'", Data.Name.c_str());
			return nullptr;
		}
		// miniaudio leaves the rate of a buffer reference unset; it resamples from this rate to the mixing rate.
		Voice->Buffer.sampleRate = Data.SampleRate;

		if (ma_sound_init_from_data_source(&Engine, &Voice->Buffer, 0, nullptr, &Voice->Sound) != MA_SUCCESS)
		{
			ma_audio_buffer_ref_uninit(&Voice->Buffer);
			PP_LOG(Audio, Error, "Cannot create a voice for sound '%s'", Data.Name.c_str());
			return nullptr;
		}
		// Velocities are not tracked, so the Doppler effect would only ever see stationary sources.
		ma_sound_set_doppler_factor(&Voice->Sound, 0.0f);

		Voices.push_back(std::move(Voice));
		return Voices.back().get();
	}

	void DestroyVoice(FVoice* Voice)
	{
		ma_sound_uninit(&Voice->Sound);
		ma_audio_buffer_ref_uninit(&Voice->Buffer);
		if (!Voice->Owner.IsNull())
		{
			EntityVoices.erase(Voice->Owner);
		}
		const auto Found =
			std::find_if(Voices.begin(),
						 Voices.end(),
						 [Voice](const std::unique_ptr<FVoice>& Candidate) { return Candidate.get() == Voice; });
		PP_CHECK(Found != Voices.end());
		std::iter_swap(Found, Voices.end() - 1);
		Voices.pop_back();
		bVoiceLimitWarned = false;
	}

	void DestroyAllVoices()
	{
		for (const std::unique_ptr<FVoice>& Voice : Voices)
		{
			ma_sound_uninit(&Voice->Sound);
			ma_audio_buffer_ref_uninit(&Voice->Buffer);
		}
		Voices.clear();
		EntityVoices.clear();
		bVoiceLimitWarned = false;
	}

	FVoice* FindEntityVoice(FEntity Entity) const
	{
		const auto Found = EntityVoices.find(Entity);
		return Found != EntityVoices.end() ? Found->second : nullptr;
	}

	/** Starts or holds a voice, as it and the game are paused or not. */
	void UpdateRunning(FVoice& Voice) const
	{
		const bool bShouldRun = !Voice.bPaused && (!bGamePaused || Voice.bPlayWhenPaused);
		if (bShouldRun != Voice.bRunning)
		{
			Voice.bRunning = bShouldRun;
			if (bShouldRun)
			{
				ma_sound_start(&Voice.Sound);
			}
			else
			{
				ma_sound_stop(&Voice.Sound);
			}
		}
	}

	static bool IsFinished(const FVoice& Voice) { return ma_sound_at_end(&Voice.Sound) == MA_TRUE; }

	bool StartEntityVoice(const FScene& Scene, FEntity Entity, const FAudioSourceComponent& Source)
	{
		if (FVoice* Existing = FindEntityVoice(Entity))
		{
			DestroyVoice(Existing);
		}
		FVoice* Voice = CreateVoice(Source.SoundId, Entity);
		if (Voice == nullptr)
		{
			return false;
		}
		ApplySourceSettings(*Voice, Source, GetWorldPosition(Scene, Entity));
		UpdateRunning(*Voice);
		EntityVoices[Entity] = Voice;
		return true;
	}

	FSoundId AddSound(FSoundData&& Data)
	{
		const FSoundId Id = NextSoundId++;
		PP_CHECKF(Id != InvalidSoundId, "Sound ids exhausted");
		Sounds.emplace(Id, std::move(Data));
		return Id;
	}

	void UpdateListener(const FScene& Scene)
	{
		const FRegistry& Registry = Scene.GetRegistry();
		FEntity ListenerEntity = NullEntity;
		Registry.ForEach<FAudioListenerComponent>(
			[&ListenerEntity](FEntity Entity, const FAudioListenerComponent&)
			{
				if (ListenerEntity.IsNull())
				{
					ListenerEntity = Entity;
				}
			});
		if (ListenerEntity.IsNull())
		{
			ListenerEntity = Scene.FindViewCamera();
		}

		glm::vec3 Position{0.0f};
		glm::vec3 Forward{0.0f, 0.0f, -1.0f};
		glm::vec3 Up{0.0f, 1.0f, 0.0f};
		if (!ListenerEntity.IsNull())
		{
			const glm::mat4 World = Scene.GetWorldMatrix(ListenerEntity);
			Position = glm::vec3(World[3]);
			const glm::vec3 WorldForward = -glm::vec3(World[2]);
			const glm::vec3 WorldUp = glm::vec3(World[1]);
			if (glm::dot(WorldForward, WorldForward) > 1e-12f && glm::dot(WorldUp, WorldUp) > 1e-12f)
			{
				Forward = glm::normalize(WorldForward);
				Up = glm::normalize(WorldUp);
			}
		}
		ma_engine_listener_set_position(&Engine, 0, Position.x, Position.y, Position.z);
		ma_engine_listener_set_direction(&Engine, 0, Forward.x, Forward.y, Forward.z);
		ma_engine_listener_set_world_up(&Engine, 0, Up.x, Up.y, Up.z);
	}

	void ConsumeSilently(double DeltaSeconds)
	{
		const double Frames =
			DeltaSeconds * static_cast<double>(ma_engine_get_sample_rate(&Engine)) + SilentFrameRemainder;
		uint64 FramesLeft = static_cast<uint64>(std::floor(Frames));
		SilentFrameRemainder = Frames - static_cast<double>(FramesLeft);

		const uint32 NumChannels = ma_engine_get_channels(&Engine);
		SilentScratch.resize(static_cast<size_t>(SilentChunkFrames) * NumChannels);
		while (FramesLeft > 0)
		{
			const uint64 Chunk = std::min<uint64>(FramesLeft, SilentChunkFrames);
			ma_engine_read_pcm_frames(&Engine, SilentScratch.data(), Chunk, nullptr);
			FramesLeft -= Chunk;
		}
	}
};

FAudioEngine::FAudioEngine() : Impl(std::make_unique<FImpl>()) {}

FAudioEngine::~FAudioEngine() = default;

std::unique_ptr<FAudioEngine> FAudioEngine::Create(const FAudioEngineDesc& Desc)
{
	PP_CHECKF(Desc.MaxVoices > 0, "The audio engine needs at least one voice");

	std::unique_ptr<FAudioEngine> AudioEngine(new FAudioEngine());
	FImpl& Impl = *AudioEngine->Impl;
	Impl.MaxVoices = Desc.MaxVoices;

	ma_engine_config Config = ma_engine_config_init();
	Config.sampleRate = Desc.SampleRate;
	Config.channels = Desc.NumChannels;

	if (Desc.bUseDevice)
	{
		if (ma_engine_init(&Config, &Impl.Engine) == MA_SUCCESS)
		{
			Impl.bEngineInitialized = true;
			Impl.Mode = EAudioOutputMode::Device;
		}
		else
		{
			PP_LOG(Audio, Warning, "No audio output device could be opened; audio will be silent");
			Impl.Mode = EAudioOutputMode::Silent;
		}
	}
	else
	{
		Impl.Mode = EAudioOutputMode::Manual;
	}

	if (!Impl.bEngineInitialized)
	{
		Config.noDevice = MA_TRUE;
		Config.sampleRate = Desc.SampleRate != 0 ? Desc.SampleRate : ManualSampleRate;
		Config.channels = Desc.NumChannels != 0 ? Desc.NumChannels : ManualNumChannels;
		const ma_result Result = ma_engine_init(&Config, &Impl.Engine);
		if (Result != MA_SUCCESS)
		{
			PP_LOG(Audio, Error, "Cannot create the audio mixer: %s", ma_result_description(Result));
			return nullptr;
		}
		Impl.bEngineInitialized = true;
	}

	PP_LOG(Audio,
		   Log,
		   "Audio engine ready: %u Hz, %u channels, %s output",
		   ma_engine_get_sample_rate(&Impl.Engine),
		   ma_engine_get_channels(&Impl.Engine),
		   Impl.Mode == EAudioOutputMode::Device   ? "device"
		   : Impl.Mode == EAudioOutputMode::Manual ? "manual"
												   : "silent");
	return AudioEngine;
}

FSoundId FAudioEngine::LoadSound(const std::filesystem::path& Path)
{
	const std::string Name = PathToUtf8(Path);
	std::ifstream File(Path, std::ios::binary);
	if (!File)
	{
		PP_LOG(Audio, Error, "Cannot open sound file '%s'", Name.c_str());
		return InvalidSoundId;
	}
	const std::vector<uint8> Bytes{std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>()};
	if (File.bad())
	{
		PP_LOG(Audio, Error, "Cannot read sound file '%s'", Name.c_str());
		return InvalidSoundId;
	}
	return LoadSoundFromMemory(Bytes, Name);
}

FSoundId FAudioEngine::LoadSoundFromMemory(std::span<const uint8> EncodedFile, std::string_view DebugName)
{
	const std::string Name(DebugName);
	if (EncodedFile.empty())
	{
		PP_LOG(Audio, Error, "Sound '%s' is empty", Name.c_str());
		return InvalidSoundId;
	}

	// Decode to float at the file's own channel count and rate; voices resample to the mixing rate as they play.
	ma_decoder_config Config = ma_decoder_config_init(ma_format_f32, 0, 0);
	ma_uint64 NumFrames = 0;
	void* Frames = nullptr;
	const ma_result Result = ma_decode_memory(EncodedFile.data(), EncodedFile.size(), &Config, &NumFrames, &Frames);
	if (Result != MA_SUCCESS)
	{
		PP_LOG(Audio, Error, "Cannot decode sound '%s': %s", Name.c_str(), ma_result_description(Result));
		return InvalidSoundId;
	}
	if (NumFrames == 0 || Config.channels == 0 || Config.sampleRate == 0)
	{
		ma_free(Frames, nullptr);
		PP_LOG(Audio, Error, "Sound '%s' contains no audio", Name.c_str());
		return InvalidSoundId;
	}

	FSoundData Data;
	Data.NumChannels = Config.channels;
	Data.SampleRate = Config.sampleRate;
	Data.NumFrames = NumFrames;
	Data.Name = Name;
	const float* Samples = static_cast<const float*>(Frames);
	Data.Samples.assign(Samples, Samples + NumFrames * Config.channels);
	ma_free(Frames, nullptr);
	return Impl->AddSound(std::move(Data));
}

FSoundId FAudioEngine::CreateSound(std::span<const float> InterleavedSamples, uint32 NumChannels, uint32 SampleRate)
{
	if (NumChannels == 0 || NumChannels > MA_MAX_CHANNELS || SampleRate == 0 || InterleavedSamples.empty() ||
		InterleavedSamples.size() % NumChannels != 0)
	{
		PP_LOG(Audio,
			   Error,
			   "Invalid PCM sound: %zu samples, %u channels, %u Hz",
			   InterleavedSamples.size(),
			   NumChannels,
			   SampleRate);
		return InvalidSoundId;
	}

	FSoundData Data;
	Data.Samples.assign(InterleavedSamples.begin(), InterleavedSamples.end());
	Data.NumChannels = NumChannels;
	Data.SampleRate = SampleRate;
	Data.NumFrames = InterleavedSamples.size() / NumChannels;
	Data.Name = "PCM";
	return Impl->AddSound(std::move(Data));
}

void FAudioEngine::UnloadSound(FSoundId Sound)
{
	const auto Found = Impl->Sounds.find(Sound);
	if (Found == Impl->Sounds.end())
	{
		return;
	}
	for (size_t Index = Impl->Voices.size(); Index > 0; --Index)
	{
		FVoice* Voice = Impl->Voices[Index - 1].get();
		if (Voice->SoundId == Sound)
		{
			Impl->DestroyVoice(Voice);
		}
	}
	Impl->Sounds.erase(Found);
}

bool FAudioEngine::IsSoundLoaded(FSoundId Sound) const
{
	return Impl->Sounds.contains(Sound);
}

double FAudioEngine::GetSoundDuration(FSoundId Sound) const
{
	const auto Found = Impl->Sounds.find(Sound);
	if (Found == Impl->Sounds.end())
	{
		return 0.0;
	}
	return static_cast<double>(Found->second.NumFrames) / static_cast<double>(Found->second.SampleRate);
}

uint32 FAudioEngine::GetNumSounds() const
{
	return static_cast<uint32>(Impl->Sounds.size());
}

bool FAudioEngine::Play(FScene& Scene, FEntity Entity)
{
	const FAudioSourceComponent* Source = Scene.GetRegistry().FindComponent<FAudioSourceComponent>(Entity);
	if (Source == nullptr)
	{
		return false;
	}
	// An explicit Play counts as the source's start, so Update will not play it again because of bPlayOnStart.
	Impl->SeenSources.insert(Entity);
	return Impl->StartEntityVoice(Scene, Entity, *Source);
}

void FAudioEngine::Stop(FEntity Entity)
{
	if (FVoice* Voice = Impl->FindEntityVoice(Entity))
	{
		Impl->DestroyVoice(Voice);
	}
}

void FAudioEngine::SetPaused(FEntity Entity, bool bPaused)
{
	FVoice* Voice = Impl->FindEntityVoice(Entity);
	if (Voice == nullptr || Voice->bPaused == bPaused || FImpl::IsFinished(*Voice))
	{
		return;
	}
	Voice->bPaused = bPaused;
	Impl->UpdateRunning(*Voice);
}

bool FAudioEngine::IsPlaying(FEntity Entity) const
{
	const FVoice* Voice = Impl->FindEntityVoice(Entity);
	return Voice != nullptr && !Voice->bPaused && !FImpl::IsFinished(*Voice);
}

bool FAudioEngine::IsPaused(FEntity Entity) const
{
	const FVoice* Voice = Impl->FindEntityVoice(Entity);
	return Voice != nullptr && Voice->bPaused;
}

double FAudioEngine::GetPlaybackPosition(FEntity Entity) const
{
	const FVoice* Voice = Impl->FindEntityVoice(Entity);
	if (Voice == nullptr || FImpl::IsFinished(*Voice))
	{
		return 0.0;
	}
	ma_uint64 Cursor = 0;
	ma_sound_get_cursor_in_pcm_frames(&Voice->Sound, &Cursor);
	const FSoundData& Data = Impl->Sounds.at(Voice->SoundId);
	return static_cast<double>(Cursor) / static_cast<double>(Data.SampleRate);
}

bool FAudioEngine::PlayOneShot(FSoundId Sound, float Volume)
{
	FVoice* Voice = Impl->CreateVoice(Sound, NullEntity);
	if (Voice == nullptr)
	{
		return false;
	}
	FAudioSourceComponent Settings;
	Settings.Volume = Volume;
	Settings.bSpatial = false;
	Settings.bPlayWhenPaused = true;
	ApplySourceSettings(*Voice, Settings, glm::vec3(0.0f));
	Impl->UpdateRunning(*Voice);
	return true;
}

bool FAudioEngine::PlayOneShotAt(FSoundId Sound, const glm::vec3& Position, float Volume)
{
	FVoice* Voice = Impl->CreateVoice(Sound, NullEntity);
	if (Voice == nullptr)
	{
		return false;
	}
	FAudioSourceComponent Settings;
	Settings.Volume = Volume;
	ApplySourceSettings(*Voice, Settings, Position);
	Impl->UpdateRunning(*Voice);
	return true;
}

void FAudioEngine::Update(FScene& Scene, double DeltaSeconds, bool bGamePaused)
{
	FRegistry& Registry = Scene.GetRegistry();
	Impl->bGamePaused = bGamePaused;

	// Reclaim finished voices and those whose source is gone. A source whose sound changed restarts with the new one.
	std::vector<FEntity> Restarts;
	for (size_t Index = Impl->Voices.size(); Index > 0; --Index)
	{
		FVoice* Voice = Impl->Voices[Index - 1].get();
		if (FImpl::IsFinished(*Voice))
		{
			Impl->DestroyVoice(Voice);
			continue;
		}
		if (Voice->Owner.IsNull())
		{
			continue;
		}
		const FAudioSourceComponent* Source = Registry.FindComponent<FAudioSourceComponent>(Voice->Owner);
		if (Source == nullptr)
		{
			Impl->DestroyVoice(Voice);
		}
		else if (Source->SoundId != Voice->SoundId)
		{
			Restarts.push_back(Voice->Owner);
			Impl->DestroyVoice(Voice);
		}
	}

	// Forget sources that were removed, so adding one again plays it on start again.
	std::erase_if(Impl->SeenSources,
				  [&Registry](FEntity Entity) { return !Registry.HasComponent<FAudioSourceComponent>(Entity); });

	Registry.ForEach<FAudioSourceComponent>(
		[this, &Scene](FEntity Entity, FAudioSourceComponent& Source)
		{
			const bool bFirstSeen = Impl->SeenSources.insert(Entity).second;
			if (bFirstSeen && Source.bPlayOnStart)
			{
				Impl->StartEntityVoice(Scene, Entity, Source);
			}
			else if (FVoice* Voice = Impl->FindEntityVoice(Entity))
			{
				ApplySourceSettings(*Voice, Source, GetWorldPosition(Scene, Entity));
			}
		});

	for (FEntity Entity : Restarts)
	{
		Impl->StartEntityVoice(Scene, Entity, Registry.GetComponent<FAudioSourceComponent>(Entity));
	}

	for (const std::unique_ptr<FVoice>& Voice : Impl->Voices)
	{
		if (!FImpl::IsFinished(*Voice))
		{
			Impl->UpdateRunning(*Voice);
		}
	}
	Impl->UpdateListener(Scene);

	if (Impl->Mode == EAudioOutputMode::Silent && DeltaSeconds > 0.0)
	{
		Impl->ConsumeSilently(DeltaSeconds);
	}
}

void FAudioEngine::RenderFrames(std::span<float> OutInterleaved)
{
	PP_CHECKF(Impl->Mode == EAudioOutputMode::Manual, "RenderFrames is only available in Manual output mode");
	const uint32 NumChannels = ma_engine_get_channels(&Impl->Engine);
	PP_CHECKF(OutInterleaved.size() % NumChannels == 0, "RenderFrames needs a whole number of frames");

	const ma_uint64 NumFrames = OutInterleaved.size() / NumChannels;
	ma_uint64 FramesRead = 0;
	if (NumFrames > 0)
	{
		ma_engine_read_pcm_frames(&Impl->Engine, OutInterleaved.data(), NumFrames, &FramesRead);
	}
	std::fill(
		OutInterleaved.begin() + static_cast<std::ptrdiff_t>(FramesRead * NumChannels), OutInterleaved.end(), 0.0f);
}

void FAudioEngine::StopAll()
{
	Impl->DestroyAllVoices();
}

void FAudioEngine::Reset()
{
	Impl->DestroyAllVoices();
	Impl->SeenSources.clear();
	Impl->bGamePaused = false;
}

void FAudioEngine::SetMasterVolume(float Volume)
{
	ma_engine_set_volume(&Impl->Engine, std::max(Volume, 0.0f));
}

float FAudioEngine::GetMasterVolume() const
{
	return ma_engine_get_volume(&Impl->Engine);
}

uint32 FAudioEngine::GetNumActiveVoices() const
{
	return static_cast<uint32>(Impl->Voices.size());
}

uint32 FAudioEngine::GetSampleRate() const
{
	return ma_engine_get_sample_rate(&Impl->Engine);
}

uint32 FAudioEngine::GetNumChannels() const
{
	return ma_engine_get_channels(&Impl->Engine);
}

EAudioOutputMode FAudioEngine::GetOutputMode() const
{
	return Impl->Mode;
}
