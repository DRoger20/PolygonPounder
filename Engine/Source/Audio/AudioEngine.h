#pragma once

#include "Core/Entity.h"
#include "Core/Scene.h"
#include "Core/System.h"

#include <glm/glm.hpp>

#include <filesystem>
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
};

/**
 * Sound loading, mixing and 3D spatialisation (miniaudio). Sounds are decoded fully into memory when loaded and can
 * be played by any number of voices at once. Entities with an FAudioSourceComponent are played, positioned and
 * stopped to match the scene by Update; one-shots are fire and forget.
 *
 * All methods must be called from one thread (the game thread). In Device mode the mixing itself runs on
 * miniaudio's audio thread.
 */
class FAudioEngine
{
public:
	/** Returns nullptr (after logging) if the mixer cannot be created. A missing output device is not an error. */
	static std::unique_ptr<FAudioEngine> Create(const FAudioEngineDesc& Desc = FAudioEngineDesc{});

	~FAudioEngine();

	FAudioEngine(const FAudioEngine&) = delete;
	FAudioEngine& operator=(const FAudioEngine&) = delete;

	// ---- Sounds ----

	/** Decodes a WAV, FLAC, MP3 or Ogg Vorbis file. Returns InvalidSoundId (after logging) on failure. */
	FSoundId LoadSound(const std::filesystem::path& Path);

	/** Decodes an encoded audio file held in memory. DebugName appears in log messages. */
	FSoundId LoadSoundFromMemory(std::span<const uint8> EncodedFile, std::string_view DebugName = "memory");

	/** Wraps raw 32-bit float PCM (frames of NumChannels interleaved samples). Returns InvalidSoundId if invalid. */
	FSoundId CreateSound(std::span<const float> InterleavedSamples, uint32 NumChannels, uint32 SampleRate);

	/** Stops every voice playing the sound, then frees it. Unknown ids are ignored. */
	void UnloadSound(FSoundId Sound);

	bool IsSoundLoaded(FSoundId Sound) const;

	/** Length in seconds at normal pitch, or 0 for an unknown id. */
	double GetSoundDuration(FSoundId Sound) const;

	uint32 GetNumSounds() const;

	// ---- Entity playback (FAudioSourceComponent) ----

	/**
	 * Starts the entity's source from the beginning, restarting it if it is already playing. Returns false if the
	 * entity has no FAudioSourceComponent, its sound is not loaded, or every voice is busy.
	 */
	bool Play(FScene& Scene, FEntity Entity);

	/** Stops the entity's source. Does nothing if it is not playing. */
	void Stop(FEntity Entity);

	/** Pauses or resumes the entity's source, keeping its position. Does nothing if it is not playing. */
	void SetPaused(FEntity Entity, bool bPaused);

	/** True while the entity's source is producing sound (started, not paused, not finished). */
	bool IsPlaying(FEntity Entity) const;

	bool IsPaused(FEntity Entity) const;

	/** Seconds into the sound the entity's source has played (wrapping when looping), or 0 when stopped. */
	double GetPlaybackPosition(FEntity Entity) const;

	// ---- One-shots ----

	/** Plays a sound once, unattenuated and unpanned (UI, music stings). Returns false if it cannot play. */
	bool PlayOneShot(FSoundId Sound, float Volume = 1.0f);

	/** Plays a sound once at a fixed world position with the default source distance settings. */
	bool PlayOneShotAt(FSoundId Sound, const glm::vec3& Position, float Volume = 1.0f);

	// ---- Mixing ----

	/**
	 * Synchronises voices with the scene: starts new sources whose bPlayOnStart is set, applies every source's
	 * settings and world position, stops voices whose entity or component is gone, moves the listener, and reclaims
	 * finished voices. In Silent mode it also consumes DeltaSeconds worth of mixed audio.
	 */
	void Update(FScene& Scene, double DeltaSeconds);

	/**
	 * Manual mode only: mixes OutInterleaved.size() / GetNumChannels() frames into OutInterleaved, whose size must be
	 * a whole number of frames.
	 */
	void RenderFrames(std::span<float> OutInterleaved);

	/** Stops every voice, entity sources and one-shots alike. */
	void StopAll();

	/** Linear gain applied to the whole mix. */
	void SetMasterVolume(float Volume);
	float GetMasterVolume() const;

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

/** Runs FAudioEngine::Update from the variable rate update of the engine loop. */
class FAudioSystem : public FSystem
{
public:
	explicit FAudioSystem(std::unique_ptr<FAudioEngine> InEngine) : Engine(std::move(InEngine)) {}

	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Engine->Update(Scene, DeltaSeconds); }

	FAudioEngine& GetEngine() { return *Engine; }
	const FAudioEngine& GetEngine() const { return *Engine; }

private:
	std::unique_ptr<FAudioEngine> Engine;
};
