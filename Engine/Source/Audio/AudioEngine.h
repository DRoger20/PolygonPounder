#pragma once

#include "Core/AudioTypes.h"
#include "Core/Entity.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

/** Where the mixed audio goes. */
enum class EAudioOutputMode : uint8
{
	/** Played through the default output device by miniaudio's audio thread. */
	Device,
	/** Nothing is audible; the caller pulls the mix with RenderFrames (tests, offline rendering). */
	Manual,
	/**
	 * No output device could be opened. Nothing is audible, but Update consumes the mix in real time so playback
	 * still progresses and sounds still finish (headless servers, machines without audio hardware).
	 */
	Silent,
};

struct FAudioEngineDesc
{
	/** Opens the default output device. When false the engine runs in Manual mode. */
	bool bUseDevice = true;
	/** Mixing sample rate in Hz. 0 uses the device's native rate (48000 in Manual mode). */
	uint32 SampleRate = 0;
	/** Output channels. 0 uses the device's native count (2 in Manual mode). */
	uint32 NumChannels = 0;
	/** Most sounds that may play at once (entity sources and one-shots together); further requests fail. */
	uint32 MaxVoices = 128;
	/**
	 * Files that last longer than this many seconds are kept as they are, and decoded while they play: a song would
	 * take seconds to decode, and ten times its file's size in memory. What plays several times at once is decoded as
	 * often.
	 */
	double StreamSeconds = 10.0;
};

/**
 * Sound loading, mixing and 3D spatialisation (miniaudio). Short sounds are decoded fully into memory when loaded, long
 * ones while they play, and each can be played by any number of voices at once. Spatial sounds echo in the reverb zone
 * that the listener is in (FReverbZoneComponent). Entities with an FAudioSourceComponent are played, positioned and
 * stopped to match the scene by Update; one-shots are fire and forget.
 *
 * All methods must be called from one thread (the game thread). In Device mode the mixing itself runs on
 * miniaudio's audio thread.
 */
class FAudioEngine final : public IAudioEngine
{
public:
	/** Returns nullptr (after logging) if the mixer cannot be created. A missing output device is not an error. */
	static std::unique_ptr<FAudioEngine> Create(const FAudioEngineDesc& Desc = FAudioEngineDesc{});

	~FAudioEngine() override;

	FAudioEngine(const FAudioEngine&) = delete;
	FAudioEngine& operator=(const FAudioEngine&) = delete;

	// ---- Sounds ----

	/** Loads a WAV, FLAC, MP3 or Ogg Vorbis file. Returns InvalidSoundId (after logging) on failure. */
	FSoundId LoadSound(const std::filesystem::path& Path);

	/**
	 * Does the part of LoadSound's work that takes long, on any thread, and returns what the engine's own thread has to
	 * call to get the sound's id. Empty (after logging) on failure.
	 */
	std::function<FSoundId()> ReadSound(const std::filesystem::path& Path) const;

	/** Loads an encoded audio file held in memory, which it copies. DebugName appears in log messages. */
	FSoundId LoadSoundFromMemory(std::span<const uint8> EncodedFile, std::string_view DebugName = "memory");

	/** Wraps raw 32-bit float PCM (frames of NumChannels interleaved samples). Returns InvalidSoundId if invalid. */
	FSoundId CreateSound(std::span<const float> InterleavedSamples, uint32 NumChannels, uint32 SampleRate);

	/** Stops every voice playing the sound, then frees it. Unknown ids are ignored. */
	void UnloadSound(FSoundId Sound);

	bool IsSoundLoaded(FSoundId Sound) const override;
	double GetSoundDuration(FSoundId Sound) const override;

	/** Whether the sound is decoded while it plays (FAudioEngineDesc::StreamSeconds). */
	bool IsSoundStreamed(FSoundId Sound) const;

	uint32 GetNumSounds() const;

	// ---- Entity playback (FAudioSourceComponent), documented on IAudioEngine ----

	bool Play(FScene& Scene, FEntity Entity) override;
	void Stop(FEntity Entity) override;
	void SetPaused(FEntity Entity, bool bPaused) override;
	bool IsPlaying(FEntity Entity) const override;
	bool IsPaused(FEntity Entity) const override;
	double GetPlaybackPosition(FEntity Entity) const override;

	// ---- One-shots ----

	bool PlayOneShot(FSoundId Sound, float Volume = 1.0f, ESoundGroup Group = ESoundGroup::Effects) override;
	bool PlayOneShotAt(FSoundId Sound,
					   const glm::vec3& Position,
					   float Volume = 1.0f,
					   ESoundGroup Group = ESoundGroup::Effects) override;

	// ---- Mixing ----

	/**
	 * Synchronises voices with the scene: starts new sources whose bPlayOnStart is set, applies every source's
	 * settings and world position, stops voices whose entity or component is gone, moves the listener, and reclaims
	 * finished voices. In Silent mode it also consumes DeltaSeconds worth of mixed audio.
	 *
	 * While the game is paused, sounds in its world wait where they are: every voice but those of sources with
	 * bPlayWhenPaused and of PlayOneShot. They go on with the first update in which it is not.
	 */
	void Update(FScene& Scene, double DeltaSeconds, bool bGamePaused = false);

	/**
	 * Manual mode only: mixes OutInterleaved.size() / GetNumChannels() frames into OutInterleaved, whose size must be
	 * a whole number of frames.
	 */
	void RenderFrames(std::span<float> OutInterleaved);

	/** Stops every voice, entity sources and one-shots alike. */
	void StopAll();

	/**
	 * Stops every voice and forgets every source Update has seen, as if the engine had just been created. Call it when
	 * the scene Update is given changes (loading a level, stopping the editor's play mode): entity handles are reused
	 * between scenes, so without it the new scene's sources would not play on start. Volumes stay.
	 */
	void Reset();

	void SetMasterVolume(float Volume) override;
	float GetMasterVolume() const override;
	void SetGroupVolume(ESoundGroup Group, float Volume) override;
	float GetGroupVolume(ESoundGroup Group) const override;

	/** Sets the master volume and those of all groups to 1, as a game that starts finds them. */
	void ResetVolumes();

	/** Voices currently allocated: playing, paused, or finished but not yet reclaimed by Update. */
	uint32 GetNumActiveVoices() const;

	uint32 GetSampleRate() const;
	uint32 GetNumChannels() const;
	EAudioOutputMode GetOutputMode() const;

private:
	FAudioEngine();

	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};

/** Runs FAudioEngine::Update from the engine loop, once per frame. */
class FAudioSystem : public FSystem
{
public:
	explicit FAudioSystem(std::unique_ptr<FAudioEngine> InEngine) : Engine(std::move(InEngine)) {}

	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Engine->Update(Scene, DeltaSeconds); }
	void OnPausedUpdate(FScene& Scene, double DeltaSeconds) override { Engine->Update(Scene, DeltaSeconds, true); }

	FAudioEngine& GetEngine() { return *Engine; }
	const FAudioEngine& GetEngine() const { return *Engine; }

private:
	std::unique_ptr<FAudioEngine> Engine;
};
