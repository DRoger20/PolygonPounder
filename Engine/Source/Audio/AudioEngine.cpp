#include "Audio/AudioEngine.h"

#include "Audio/Reverb.h"
#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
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
	/** Decoded, or none for a sound that is decoded while it plays. */
	std::vector<float> Samples;
	/** The file of a sound that is decoded while it plays. */
	std::vector<uint8> Encoded;
	uint32 NumChannels = 0;
	uint32 SampleRate = 0;
	uint64 NumFrames = 0;
	std::string Name;

	bool IsStreamed() const { return !Encoded.empty(); }
};

/** One playing sound. Heap allocated because miniaudio keeps pointers to its members. */
struct FVoice
{
	/** What it plays from: the decoded samples, or a decoder of its own. */
	ma_audio_buffer_ref Buffer{};
	std::unique_ptr<ma_decoder> Decoder;
	ma_sound Sound{};
	FSoundId SoundId = InvalidSoundId;
	ESoundGroup Group = ESoundGroup::Effects;
	/** Without that of its group. */
	float Volume = 1.0f;
	/** It is in the room around the listener, rather than in the player's ears. */
	bool bInRoom = false;
	/** NullEntity for one-shots. */
	FEntity Owner = NullEntity;
	/** Paused with SetPaused. */
	bool bPaused = false;
	/** It goes on while the game is paused. */
	bool bPlayWhenPaused = false;
	/** miniaudio plays it: it is not paused, and neither is the game, unless it plays then. */
	bool bRunning = false;

	FVoice() = default;
	~FVoice()
	{
		if (bSoundCreated)
		{
			ma_sound_uninit(&Sound);
		}
		if (Decoder)
		{
			ma_decoder_uninit(Decoder.get());
		}
		else if (bBufferCreated)
		{
			ma_audio_buffer_ref_uninit(&Buffer);
		}
	}

	FVoice(const FVoice&) = delete;
	FVoice& operator=(const FVoice&) = delete;

	bool bBufferCreated = false;
	bool bSoundCreated = false;
};

/** The node of the mixer that spatial sounds go through: it passes them on, with the echoes of the room. */
class FRoom
{
public:
	FRoom() = default;
	~FRoom()
	{
		if (bCreated)
		{
			ma_node_uninit(&Node.Base, nullptr);
		}
	}

	FRoom(const FRoom&) = delete;
	FRoom& operator=(const FRoom&) = delete;

	bool Init(ma_engine& Engine)
	{
		NumChannels = ma_engine_get_channels(&Engine);
		Reverb = std::make_unique<FReverb>(ma_engine_get_sample_rate(&Engine));
		static const ma_node_vtable Table = {
			&FRoom::Process, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT};
		ma_node_config Config = ma_node_config_init();
		Config.vtable = &Table;
		Config.pInputChannels = &NumChannels;
		Config.pOutputChannels = &NumChannels;
		Node.Room = this;
		ma_node_graph* const Graph = ma_engine_get_node_graph(&Engine);
		if (ma_node_init(Graph, &Config, nullptr, &Node.Base) != MA_SUCCESS)
		{
			return false;
		}
		bCreated = true;
		return ma_node_attach_output_bus(&Node.Base, 0, ma_node_graph_get_endpoint(Graph), 0) == MA_SUCCESS;
	}

	ma_node* GetNode() { return &Node.Base; }

	void SetSettings(const FReverbSettings& Settings)
	{
		Volume.store(Settings.Volume, std::memory_order_relaxed);
		DecayTime.store(Settings.DecayTime, std::memory_order_relaxed);
		Damping.store(Settings.Damping, std::memory_order_relaxed);
	}

	/** Lets no echo of before be heard any more. */
	void Clear() { bClear.store(true, std::memory_order_relaxed); }

private:
	/** What miniaudio knows of it, which has to begin with its own part. */
	struct FNode
	{
		ma_node_base Base;
		FRoom* Room;
	};

	/** Called on the audio thread. */
	static void
	Process(ma_node* Self, const float** FramesIn, ma_uint32* NumFramesIn, float** FramesOut, ma_uint32* NumFramesOut)
	{
		FRoom& Room = *static_cast<FNode*>(Self)->Room;
		const ma_uint32 NumOut = *NumFramesOut;
		const float* const In = FramesIn != nullptr ? FramesIn[0] : nullptr;
		const ma_uint32 NumIn = In != nullptr ? std::min(*NumFramesIn, NumOut) : 0;
		const size_t NumSamplesIn = static_cast<size_t>(NumIn) * Room.NumChannels;
		const size_t NumSamplesOut = static_cast<size_t>(NumOut) * Room.NumChannels;
		float* const Out = FramesOut[0];
		if (NumIn > 0)
		{
			std::copy_n(In, NumSamplesIn, Out);
		}
		std::fill(Out + NumSamplesIn, Out + NumSamplesOut, 0.0f);

		if (Room.bClear.exchange(false, std::memory_order_relaxed))
		{
			Room.Reverb->Clear();
		}
		const FReverbSettings Settings{Room.Volume.load(std::memory_order_relaxed),
									   Room.DecayTime.load(std::memory_order_relaxed),
									   Room.Damping.load(std::memory_order_relaxed)};
		if (NumIn > 0)
		{
			Room.Reverb->Process(In, Out, NumIn, Room.NumChannels, Settings);
		}
		if (NumOut > NumIn)
		{
			Room.Reverb->Process(nullptr, Out + NumSamplesIn, NumOut - NumIn, Room.NumChannels, Settings);
		}
	}

	FNode Node{};
	bool bCreated = false;
	ma_uint32 NumChannels = 0;
	/** The audio thread's. */
	std::unique_ptr<FReverb> Reverb;
	std::atomic<float> Volume = 0.0f;
	std::atomic<float> DecayTime = 1.0f;
	std::atomic<float> Damping = 0.0f;
	std::atomic<bool> bClear = false;
};

/** A sound to be decoded while it plays, if the file can be read and lasts longer than MinSeconds. */
std::optional<FSoundData> MakeStreamedSound(std::span<const uint8> EncodedFile, double MinSeconds)
{
	const ma_decoder_config Config = ma_decoder_config_init(ma_format_f32, 0, 0);
	ma_decoder Decoder;
	if (ma_decoder_init_memory(EncodedFile.data(), EncodedFile.size(), &Config, &Decoder) != MA_SUCCESS)
	{
		return std::nullopt;
	}
	FSoundData Data;
	Data.NumChannels = Decoder.outputChannels;
	Data.SampleRate = Decoder.outputSampleRate;
	ma_uint64 NumFrames = 0;
	const bool bKnown = ma_decoder_get_length_in_pcm_frames(&Decoder, &NumFrames) == MA_SUCCESS;
	ma_decoder_uninit(&Decoder);
	Data.NumFrames = NumFrames;
	if (!bKnown || Data.NumChannels == 0 || Data.SampleRate == 0 ||
		static_cast<double>(NumFrames) <= MinSeconds * static_cast<double>(Data.SampleRate))
	{
		return std::nullopt;
	}
	Data.Encoded.assign(EncodedFile.begin(), EncodedFile.end());
	return Data;
}

/** A sound from a file's bytes, decoded unless it lasts longer than StreamSeconds; nothing, after logging why. */
std::optional<FSoundData> DecodeSound(std::span<const uint8> EncodedFile, const std::string& Name, double StreamSeconds)
{
	if (EncodedFile.empty())
	{
		PP_LOG(Audio, Error, "Sound '%s' is empty", Name.c_str());
		return std::nullopt;
	}
	if (std::optional<FSoundData> Streamed = MakeStreamedSound(EncodedFile, StreamSeconds))
	{
		Streamed->Name = Name;
		return Streamed;
	}

	// Decode to float at the file's own channel count and rate; voices resample to the mixing rate as they play.
	ma_decoder_config Config = ma_decoder_config_init(ma_format_f32, 0, 0);
	ma_uint64 NumFrames = 0;
	void* Frames = nullptr;
	const ma_result Result = ma_decode_memory(EncodedFile.data(), EncodedFile.size(), &Config, &NumFrames, &Frames);
	if (Result != MA_SUCCESS)
	{
		PP_LOG(Audio, Error, "Cannot decode sound '%s': %s", Name.c_str(), ma_result_description(Result));
		return std::nullopt;
	}
	if (NumFrames == 0 || Config.channels == 0 || Config.sampleRate == 0)
	{
		ma_free(Frames, nullptr);
		PP_LOG(Audio, Error, "Sound '%s' contains no audio", Name.c_str());
		return std::nullopt;
	}

	FSoundData Data;
	Data.NumChannels = Config.channels;
	Data.SampleRate = Config.sampleRate;
	Data.NumFrames = NumFrames;
	Data.Name = Name;
	const float* Samples = static_cast<const float*>(Frames);
	Data.Samples.assign(Samples, Samples + NumFrames * Config.channels);
	ma_free(Frames, nullptr);
	return Data;
}

/** What the room around a place is like: its zones one over the other, the largest first. */
FReverbSettings GetReverbAt(const FScene& Scene, const glm::vec3& Position)
{
	struct FZone
	{
		FReverbSettings Settings;
		float Weight = 0.0f;
		float Volume = 0.0f;
	};
	std::vector<FZone> Zones;
	Scene.GetRegistry().ForEach<FReverbZoneComponent>(
		[&](FEntity Entity, const FReverbZoneComponent& Zone)
		{
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			const glm::vec3 Offset = Position - glm::vec3(World[3]);
			glm::vec3 Outside{0.0f};
			glm::vec3 Size{0.0f};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const glm::vec3 Column(World[Axis]);
				const float Scale = glm::length(Column);
				Size[Axis] = std::abs(Zone.Size[Axis]) * Scale;
				const float Along = Scale > 0.0f ? std::abs(glm::dot(Offset, Column / Scale)) : 0.0f;
				Outside[Axis] = std::max(Along - Size[Axis] * 0.5f, 0.0f);
			}
			const float Distance = glm::length(Outside);
			const float Weight = Distance <= 0.0f ? 1.0f
								 : Zone.BlendDistance > 0.0f
									 ? std::clamp(1.0f - Distance / Zone.BlendDistance, 0.0f, 1.0f)
									 : 0.0f;
			if (Weight > 0.0f)
			{
				Zones.push_back(
					{{std::max(Zone.Volume, 0.0f), Zone.DecayTime, Zone.Damping}, Weight, Size.x * Size.y * Size.z});
			}
		});
	std::stable_sort(Zones.begin(), Zones.end(), [](const FZone& A, const FZone& B) { return A.Volume > B.Volume; });

	FReverbSettings Room;
	for (const FZone& Zone : Zones)
	{
		// Without echoes yet, there is nothing whose length could change.
		const float ShapeWeight = Room.Volume > 0.0f ? Zone.Weight : 1.0f;
		Room.Volume += (Zone.Settings.Volume - Room.Volume) * Zone.Weight;
		Room.DecayTime += (Zone.Settings.DecayTime - Room.DecayTime) * ShapeWeight;
		Room.Damping += (Zone.Settings.Damping - Room.Damping) * ShapeWeight;
	}
	return Room;
}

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

} // namespace

struct FAudioEngine::FImpl
{
	ma_engine Engine{};
	bool bEngineInitialized = false;
	std::unique_ptr<FRoom> Room;
	EAudioOutputMode Mode = EAudioOutputMode::Manual;
	uint32 MaxVoices = 0;
	double StreamSeconds = 0.0;

	std::unordered_map<FSoundId, FSoundData> Sounds;
	FSoundId NextSoundId = 0;

	std::vector<std::unique_ptr<FVoice>> Voices;
	std::unordered_map<FEntity, FVoice*> EntityVoices;
	/** Sources that have already had their chance to play on start. */
	std::unordered_set<FEntity> SeenSources;
	std::array<float, NumSoundGroups> GroupVolumes{1.0f, 1.0f, 1.0f, 1.0f};
	bool bVoiceLimitWarned = false;
	/** As of the latest update. */
	bool bGamePaused = false;

	std::vector<float> SilentScratch;
	double SilentFrameRemainder = 0.0;

	~FImpl()
	{
		DestroyAllVoices();
		Room.reset();
		if (bEngineInitialized)
		{
			ma_engine_uninit(&Engine);
		}
	}

	void UpdateVolume(FVoice& Voice)
	{
		ma_sound_set_volume(&Voice.Sound, Voice.Volume * GroupVolumes[static_cast<size_t>(Voice.Group)]);
	}

	/** Applies every FAudioSourceComponent setting to a voice. Out of range values are clamped. */
	void ApplySourceSettings(FVoice& Voice, const FAudioSourceComponent& Source, const glm::vec3& Position);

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
		ma_data_source* Source = &Voice->Buffer;
		if (Data.IsStreamed())
		{
			auto Decoder = std::make_unique<ma_decoder>();
			const ma_decoder_config Config = ma_decoder_config_init(ma_format_f32, Data.NumChannels, Data.SampleRate);
			if (ma_decoder_init_memory(Data.Encoded.data(), Data.Encoded.size(), &Config, Decoder.get()) != MA_SUCCESS)
			{
				PP_LOG(Audio, Error, "Cannot create a decoder for sound '%s'", Data.Name.c_str());
				return nullptr;
			}
			Voice->Decoder = std::move(Decoder);
			Source = Voice->Decoder.get();
		}
		else if (ma_audio_buffer_ref_init(
					 ma_format_f32, Data.NumChannels, Data.Samples.data(), Data.NumFrames, &Voice->Buffer) ==
				 MA_SUCCESS)
		{
			Voice->bBufferCreated = true;
			// miniaudio leaves the rate of a buffer reference unset; it resamples from this rate to the mixing rate.
			Voice->Buffer.sampleRate = Data.SampleRate;
		}
		else
		{
			PP_LOG(Audio, Error, "Cannot create a playback buffer for sound '%s'", Data.Name.c_str());
			return nullptr;
		}

		if (ma_sound_init_from_data_source(&Engine, Source, 0, nullptr, &Voice->Sound) != MA_SUCCESS)
		{
			PP_LOG(Audio, Error, "Cannot create a voice for sound '%s'", Data.Name.c_str());
			return nullptr;
		}
		Voice->bSoundCreated = true;
		// Velocities are not tracked, so the Doppler effect would only ever see stationary sources.
		ma_sound_set_doppler_factor(&Voice->Sound, 0.0f);

		Voices.push_back(std::move(Voice));
		return Voices.back().get();
	}

	void DestroyVoice(FVoice* Voice)
	{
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
		Room->SetSettings(GetReverbAt(Scene, Position));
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

void FAudioEngine::FImpl::ApplySourceSettings(FVoice& Voice,
											  const FAudioSourceComponent& Source,
											  const glm::vec3& Position)
{
	ma_sound* Sound = &Voice.Sound;
	Voice.bPlayWhenPaused = Source.bPlayWhenPaused;
	Voice.Group = static_cast<size_t>(Source.Group) < NumSoundGroups ? Source.Group : ESoundGroup::Effects;
	Voice.Volume = std::max(Source.Volume, 0.0f);
	UpdateVolume(Voice);
	const bool bInRoom = Source.bSpatial && Source.bReverb;
	if (bInRoom != Voice.bInRoom)
	{
		Voice.bInRoom = bInRoom;
		ma_node_attach_output_bus(Sound, 0, bInRoom ? Room->GetNode() : ma_engine_get_endpoint(&Engine), 0);
	}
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

FAudioEngine::FAudioEngine() : Impl(std::make_unique<FImpl>()) {}

FAudioEngine::~FAudioEngine() = default;

std::unique_ptr<FAudioEngine> FAudioEngine::Create(const FAudioEngineDesc& Desc)
{
	PP_CHECKF(Desc.MaxVoices > 0, "The audio engine needs at least one voice");

	std::unique_ptr<FAudioEngine> AudioEngine(new FAudioEngine());
	FImpl& Impl = *AudioEngine->Impl;
	Impl.MaxVoices = Desc.MaxVoices;
	Impl.StreamSeconds = Desc.StreamSeconds;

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
	Impl.Room = std::make_unique<FRoom>();
	if (!Impl.Room->Init(Impl.Engine))
	{
		PP_LOG(Audio, Error, "Cannot create the audio mixer's reverb");
		return nullptr;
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
	const std::function<FSoundId()> Finish = ReadSound(Path);
	return Finish ? Finish() : InvalidSoundId;
}

std::function<FSoundId()> FAudioEngine::ReadSound(const std::filesystem::path& Path) const
{
	const std::string Name = PathToUtf8(Path);
	std::ifstream File(Path, std::ios::binary);
	if (!File)
	{
		PP_LOG(Audio, Error, "Cannot open sound file '%s'", Name.c_str());
		return {};
	}
	const std::vector<uint8> Bytes{std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>()};
	if (File.bad())
	{
		PP_LOG(Audio, Error, "Cannot read sound file '%s'", Name.c_str());
		return {};
	}
	std::optional<FSoundData> Sound = DecodeSound(Bytes, Name, Impl->StreamSeconds);
	if (!Sound)
	{
		return {};
	}
	return [this, Shared = std::make_shared<FSoundData>(std::move(*Sound))]()
	{ return Impl->AddSound(std::move(*Shared)); };
}

FSoundId FAudioEngine::LoadSoundFromMemory(std::span<const uint8> EncodedFile, std::string_view DebugName)
{
	std::optional<FSoundData> Sound = DecodeSound(EncodedFile, std::string(DebugName), Impl->StreamSeconds);
	return Sound ? Impl->AddSound(std::move(*Sound)) : InvalidSoundId;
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

bool FAudioEngine::IsSoundStreamed(FSoundId Sound) const
{
	const auto Found = Impl->Sounds.find(Sound);
	return Found != Impl->Sounds.end() && Found->second.IsStreamed();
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

bool FAudioEngine::PlayOneShot(FSoundId Sound, float Volume, ESoundGroup Group)
{
	FVoice* Voice = Impl->CreateVoice(Sound, NullEntity);
	if (Voice == nullptr)
	{
		return false;
	}
	FAudioSourceComponent Settings;
	Settings.Volume = Volume;
	Settings.Group = Group;
	Settings.bSpatial = false;
	Settings.bPlayWhenPaused = true;
	Impl->ApplySourceSettings(*Voice, Settings, glm::vec3(0.0f));
	Impl->UpdateRunning(*Voice);
	return true;
}

bool FAudioEngine::PlayOneShotAt(FSoundId Sound, const glm::vec3& Position, float Volume, ESoundGroup Group)
{
	FVoice* Voice = Impl->CreateVoice(Sound, NullEntity);
	if (Voice == nullptr)
	{
		return false;
	}
	FAudioSourceComponent Settings;
	Settings.Volume = Volume;
	Settings.Group = Group;
	Impl->ApplySourceSettings(*Voice, Settings, Position);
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
				Impl->ApplySourceSettings(*Voice, Source, GetWorldPosition(Scene, Entity));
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
	Impl->Room->Clear();
}

void FAudioEngine::SetMasterVolume(float Volume)
{
	ma_engine_set_volume(&Impl->Engine, std::max(Volume, 0.0f));
}

float FAudioEngine::GetMasterVolume() const
{
	return ma_engine_get_volume(&Impl->Engine);
}

void FAudioEngine::SetGroupVolume(ESoundGroup Group, float Volume)
{
	PP_CHECKF(static_cast<size_t>(Group) < NumSoundGroups, "Not a sound group");
	Impl->GroupVolumes[static_cast<size_t>(Group)] = std::max(Volume, 0.0f);
	for (const std::unique_ptr<FVoice>& Voice : Impl->Voices)
	{
		Impl->UpdateVolume(*Voice);
	}
}

float FAudioEngine::GetGroupVolume(ESoundGroup Group) const
{
	PP_CHECKF(static_cast<size_t>(Group) < NumSoundGroups, "Not a sound group");
	return Impl->GroupVolumes[static_cast<size_t>(Group)];
}

void FAudioEngine::ResetVolumes()
{
	SetMasterVolume(1.0f);
	for (size_t Group = 0; Group < NumSoundGroups; ++Group)
	{
		SetGroupVolume(static_cast<ESoundGroup>(Group), 1.0f);
	}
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
