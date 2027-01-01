#include <doctest/doctest.h>

#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#include "Core/Log.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace
{
constexpr uint32 SampleRate = 48000;
/** Frames rendered before measuring spatial sounds, covering miniaudio's 8 ms gain smoothing. */
constexpr uint32 WarmUpFrames = 2048;

std::unique_ptr<FAudioEngine> MakeManualEngine(uint32 MaxVoices = 128)
{
	FAudioEngineDesc Desc;
	Desc.bUseDevice = false;
	Desc.SampleRate = SampleRate;
	Desc.NumChannels = 2;
	Desc.MaxVoices = MaxVoices;
	std::unique_ptr<FAudioEngine> Engine = FAudioEngine::Create(Desc);
	REQUIRE(Engine != nullptr);
	return Engine;
}

/** A mono sound holding the same sample value throughout, so the mixed level is easy to predict. */
FSoundId MakeConstantSound(FAudioEngine& Engine, float Value, uint32 NumFrames, uint32 Rate = SampleRate)
{
	const std::vector<float> Samples(NumFrames, Value);
	const FSoundId Sound = Engine.CreateSound(Samples, 1, Rate);
	REQUIRE(Sound != InvalidSoundId);
	return Sound;
}

std::vector<float> Render(FAudioEngine& Engine, uint32 NumFrames)
{
	std::vector<float> Out(static_cast<size_t>(NumFrames) * Engine.GetNumChannels(), -123.0f);
	Engine.RenderFrames(Out);
	return Out;
}

struct FLevels
{
	float Left = 0.0f;
	float Right = 0.0f;
};

/** Mean absolute sample value of each stereo channel. */
FLevels MeasureLevels(const std::vector<float>& Stereo)
{
	FLevels Levels;
	const size_t NumFrames = Stereo.size() / 2;
	for (size_t Frame = 0; Frame < NumFrames; ++Frame)
	{
		Levels.Left += std::abs(Stereo[Frame * 2]);
		Levels.Right += std::abs(Stereo[Frame * 2 + 1]);
	}
	Levels.Left /= static_cast<float>(NumFrames);
	Levels.Right /= static_cast<float>(NumFrames);
	return Levels;
}

bool IsSilent(const std::vector<float>& Samples)
{
	return std::all_of(Samples.begin(), Samples.end(), [](float Sample) { return Sample == 0.0f; });
}

/** Level of a spatial sound after the gain smoothing has settled. */
FLevels MeasureSettledLevels(FAudioEngine& Engine)
{
	Render(Engine, WarmUpFrames);
	return MeasureLevels(Render(Engine, 2048));
}

/** Minimal 16-bit PCM WAV encoder for test data. */
std::vector<uint8> EncodeWav16(const std::vector<float>& Interleaved, uint16 NumChannels, uint32 Rate)
{
	std::vector<uint8> Bytes;
	const auto Put16 = [&Bytes](uint32 Value)
	{
		Bytes.push_back(static_cast<uint8>(Value & 0xFFu));
		Bytes.push_back(static_cast<uint8>((Value >> 8) & 0xFFu));
	};
	const auto Put32 = [&Put16](uint32 Value)
	{
		Put16(Value & 0xFFFFu);
		Put16(Value >> 16);
	};
	const auto PutTag = [&Bytes](const char* Tag) { Bytes.insert(Bytes.end(), Tag, Tag + 4); };

	const uint32 DataSize = static_cast<uint32>(Interleaved.size() * 2);
	PutTag("RIFF");
	Put32(36 + DataSize);
	PutTag("WAVE");
	PutTag("fmt ");
	Put32(16);
	Put16(1);
	Put16(NumChannels);
	Put32(Rate);
	Put32(Rate * NumChannels * 2u);
	Put16(NumChannels * 2u);
	Put16(16);
	PutTag("data");
	Put32(DataSize);
	for (float Sample : Interleaved)
	{
		const int32 Quantised = static_cast<int32>(std::lround(std::clamp(Sample, -1.0f, 1.0f) * 32767.0f));
		Put16(static_cast<uint32>(static_cast<uint16>(static_cast<int16>(Quantised))));
	}
	return Bytes;
}

/** Captures error and warning log lines for the lifetime of the object. */
struct FLogCapture
{
	std::vector<std::string> Messages;

	FLogCapture()
	{
		FLog::SetSink(
			[this](ELogVerbosity Verbosity, const char*, const std::string& Message)
			{
				if (Verbosity <= ELogVerbosity::Warning)
				{
					Messages.push_back(Message);
				}
			});
	}

	~FLogCapture() { FLog::SetSink(nullptr); }

	FLogCapture(const FLogCapture&) = delete;
	FLogCapture& operator=(const FLogCapture&) = delete;
};

struct FAudioFixture
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FScene Scene;

	FEntity MakeSource(FSoundId Sound, const glm::vec3& Position = glm::vec3(0.0f), bool bSpatial = false)
	{
		const FEntity Entity = Scene.CreateEntity("Source");
		Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = Position;
		FAudioSourceComponent& Source = Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Entity);
		Source.SoundId = Sound;
		Source.bSpatial = bSpatial;
		return Entity;
	}

	FAudioSourceComponent& Source(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FAudioSourceComponent>(Entity);
	}

	FTransformComponent& Transform(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}

	void Update() { Engine->Update(Scene, 1.0 / 60.0); }
};
} // namespace

TEST_CASE("Audio engine in manual mode mixes silence when nothing plays")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	CHECK(Engine->GetOutputMode() == EAudioOutputMode::Manual);
	CHECK(Engine->GetSampleRate() == SampleRate);
	CHECK(Engine->GetNumChannels() == 2);
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK(Engine->GetMasterVolume() == doctest::Approx(1.0f));
	CHECK(IsSilent(Render(*Engine, 512)));
}

TEST_CASE("Audio engine in manual mode defaults to 48 kHz stereo and honours other formats")
{
	FAudioEngineDesc Desc;
	Desc.bUseDevice = false;
	std::unique_ptr<FAudioEngine> Default = FAudioEngine::Create(Desc);
	REQUIRE(Default != nullptr);
	CHECK(Default->GetSampleRate() == 48000);
	CHECK(Default->GetNumChannels() == 2);

	Desc.SampleRate = 44100;
	Desc.NumChannels = 1;
	std::unique_ptr<FAudioEngine> Mono = FAudioEngine::Create(Desc);
	REQUIRE(Mono != nullptr);
	CHECK(Mono->GetSampleRate() == 44100);
	CHECK(Mono->GetNumChannels() == 1);
	CHECK(Mono->PlayOneShot(MakeConstantSound(*Mono, 0.5f, 4410, 44100)));
	const std::vector<float> Out = Render(*Mono, 1000);
	CHECK(Out.size() == 1000);
	CHECK(Out[500] == doctest::Approx(0.5f).epsilon(0.01));
}

TEST_CASE("Audio engine creates sounds from PCM and rejects invalid PCM")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FLogCapture Log;

	const std::vector<float> Stereo(9600, 0.25f);
	const FSoundId Sound = Engine->CreateSound(Stereo, 2, 48000);
	REQUIRE(Sound != InvalidSoundId);
	CHECK(Engine->IsSoundLoaded(Sound));
	CHECK(Engine->GetNumSounds() == 1);
	CHECK(Engine->GetSoundDuration(Sound) == doctest::Approx(0.1));

	CHECK(Engine->CreateSound(Stereo, 0, 48000) == InvalidSoundId);
	CHECK(Engine->CreateSound(Stereo, 2, 0) == InvalidSoundId);
	CHECK(Engine->CreateSound({}, 1, 48000) == InvalidSoundId);
	const std::vector<float> Ragged(9601, 0.25f);
	CHECK(Engine->CreateSound(Ragged, 2, 48000) == InvalidSoundId);
	CHECK(Log.Messages.size() == 4);
	CHECK(Engine->GetNumSounds() == 1);

	Engine->UnloadSound(Sound);
	CHECK_FALSE(Engine->IsSoundLoaded(Sound));
	CHECK(Engine->GetSoundDuration(Sound) == 0.0);
	CHECK(Engine->GetNumSounds() == 0);
	Engine->UnloadSound(Sound);
	Engine->UnloadSound(InvalidSoundId);

	// Ids are never reused, so a stale id cannot silently refer to a newer sound.
	const FSoundId Next = Engine->CreateSound(Stereo, 2, 48000);
	CHECK(Next != Sound);
	CHECK_FALSE(Engine->IsSoundLoaded(Sound));
}

TEST_CASE("Audio engine decodes WAV files from memory and from disk")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();

	// Stereo at 22050 Hz with a constant level per channel: the voice resamples it to the 48 kHz mix.
	std::vector<float> Interleaved;
	for (int32 Frame = 0; Frame < 4410; ++Frame)
	{
		Interleaved.push_back(0.5f);
		Interleaved.push_back(-0.25f);
	}
	const std::vector<uint8> Wav = EncodeWav16(Interleaved, 2, 22050);

	const FSoundId FromMemory = Engine->LoadSoundFromMemory(Wav, "test.wav");
	REQUIRE(FromMemory != InvalidSoundId);
	CHECK(Engine->GetSoundDuration(FromMemory) == doctest::Approx(0.2));

	REQUIRE(Engine->PlayOneShot(FromMemory));
	const std::vector<float> Out = Render(*Engine, 4800);
	CHECK(Out[2000 * 2] == doctest::Approx(0.5f).epsilon(0.001));
	CHECK(Out[2000 * 2 + 1] == doctest::Approx(-0.25f).epsilon(0.001));

	const std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_test_sound.wav";
	{
		std::ofstream File(Path, std::ios::binary | std::ios::trunc);
		REQUIRE(File);
		File.write(reinterpret_cast<const char*>(Wav.data()), static_cast<std::streamsize>(Wav.size()));
	}
	const FSoundId FromFile = Engine->LoadSound(Path);
	std::filesystem::remove(Path);
	REQUIRE(FromFile != InvalidSoundId);
	CHECK(Engine->GetSoundDuration(FromFile) == doctest::Approx(0.2));
}

TEST_CASE("Audio engine decodes FLAC, Ogg Vorbis and MP3 files")
{
	// Each file holds 5512 frames (0.25 s) of a 440 Hz sine with a peak of 0.5 at 22050 Hz. The FLAC is stereo with a
	// silent right channel; the lossy files are mono, which the mixer spreads to both channels.
	struct FCase
	{
		const char* File;
		bool bStereo;
		/** Lossy encoders pad the stream, so their duration is less exact. */
		double DurationTolerance;
	};
	const FCase Cases[] = {
		{"Sine440Stereo.flac", true, 1e-6},
		{"Sine440Mono.ogg", false, 1e-3},
		{"Sine440Mono.mp3", false, 0.1},
	};

	for (const FCase& Case : Cases)
	{
		const std::string FileName = Case.File;
		CAPTURE(FileName);
		std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
		const FSoundId Sound = Engine->LoadSound(std::filesystem::path(PP_TEST_DATA_DIR) / "Audio" / Case.File);
		REQUIRE(Sound != InvalidSoundId);
		const double ExpectedDuration = 5512.0 / 22050.0;
		CHECK(std::abs(Engine->GetSoundDuration(Sound) - ExpectedDuration) <= Case.DurationTolerance);

		REQUIRE(Engine->PlayOneShot(Sound));
		const std::vector<float> Out = Render(*Engine, 9600);
		float PeakLeft = 0.0f;
		float PeakRight = 0.0f;
		for (size_t Frame = 0; Frame < 9600; ++Frame)
		{
			PeakLeft = std::max(PeakLeft, std::abs(Out[Frame * 2]));
			PeakRight = std::max(PeakRight, std::abs(Out[Frame * 2 + 1]));
		}
		CHECK(PeakLeft == doctest::Approx(0.5f).epsilon(0.1));
		if (Case.bStereo)
		{
			CHECK(PeakRight < 0.001f);
		}
		else
		{
			CHECK(PeakRight == doctest::Approx(PeakLeft));
		}
	}
}

TEST_CASE("Audio engine reports missing, empty and corrupt sound files")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FLogCapture Log;

	CHECK(Engine->LoadSound(std::filesystem::temp_directory_path() / "pp_missing_sound.wav") == InvalidSoundId);
	CHECK(Engine->LoadSoundFromMemory({}, "empty") == InvalidSoundId);
	const std::vector<uint8> Garbage(256, 0x5A);
	CHECK(Engine->LoadSoundFromMemory(Garbage, "garbage") == InvalidSoundId);
	CHECK(Log.Messages.size() == 3);
	CHECK(Engine->GetNumSounds() == 0);
}

TEST_CASE_FIXTURE(FAudioFixture, "Non-spatial sources play at their volume and stop at the end of the sound")
{
	const FSoundId Sound = MakeConstantSound(*Engine, 0.8f, 4800);
	const FEntity Entity = MakeSource(Sound);
	Source(Entity).Volume = 0.5f;

	Update();
	CHECK(Engine->IsPlaying(Entity));
	CHECK(Engine->GetNumActiveVoices() == 1);

	const std::vector<float> First = Render(*Engine, 2400);
	CHECK(First[1200 * 2] == doctest::Approx(0.4f).epsilon(0.001));
	CHECK(First[1200 * 2 + 1] == doctest::Approx(0.4f).epsilon(0.001));
	CHECK(Engine->GetPlaybackPosition(Entity) == doctest::Approx(0.05).epsilon(0.01));

	const std::vector<float> Rest = Render(*Engine, 4800);
	CHECK(IsSilent(std::vector<float>(Rest.begin() + 2600 * 2, Rest.end())));
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(Engine->GetPlaybackPosition(Entity) == 0.0);

	Update();
	CHECK(Engine->GetNumActiveVoices() == 0);
	// bPlayOnStart fires once per component, not every time the sound finishes.
	Update();
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(Engine->GetNumActiveVoices() == 0);
}

TEST_CASE_FIXTURE(FAudioFixture, "Looping sources keep playing until stopped")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 480));
	Source(Entity).bLoop = true;
	Update();

	const std::vector<float> Out = Render(*Engine, 480 * 10);
	CHECK(Out[480 * 9 * 2 + 100] == doctest::Approx(0.5f).epsilon(0.001));
	Update();
	CHECK(Engine->IsPlaying(Entity));
	CHECK(Engine->GetPlaybackPosition(Entity) < 0.01 + 1e-6);

	Engine->Stop(Entity);
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK(IsSilent(Render(*Engine, 256)));
	Engine->Stop(Entity);
}

TEST_CASE_FIXTURE(FAudioFixture, "Sources without bPlayOnStart wait for Play, and Play restarts a playing source")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 48000));
	Source(Entity).bPlayOnStart = false;
	Update();
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(IsSilent(Render(*Engine, 256)));

	REQUIRE(Engine->Play(Scene, Entity));
	CHECK(Engine->IsPlaying(Entity));
	Render(*Engine, 24000);
	CHECK(Engine->GetPlaybackPosition(Entity) == doctest::Approx(0.5).epsilon(0.01));

	REQUIRE(Engine->Play(Scene, Entity));
	CHECK(Engine->GetNumActiveVoices() == 1);
	CHECK(Engine->GetPlaybackPosition(Entity) == 0.0);
	Update();
	CHECK(Engine->IsPlaying(Entity));
}

TEST_CASE_FIXTURE(FAudioFixture, "After Reset, a new scene's sources play on start even where entity handles repeat")
{
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, 48000);
	const FEntity First = MakeSource(Sound);
	Update();
	REQUIRE(Engine->IsPlaying(First));

	// A scene replaced by a copy (the editor stopping play mode): the same handle, a new source.
	FScene Replacement;
	const FEntity Copy = Replacement.CreateEntity("Source");
	Replacement.GetRegistry().AddComponent<FAudioSourceComponent>(Copy).SoundId = Sound;
	REQUIRE(Copy == First);
	Engine->Update(Replacement, 1.0 / 60.0);
	// Without a reset the engine takes it for the source it already started.
	Engine->StopAll();
	Engine->Update(Replacement, 1.0 / 60.0);
	CHECK_FALSE(Engine->IsPlaying(Copy));

	Engine->Reset();
	CHECK(Engine->GetNumActiveVoices() == 0);
	Engine->Update(Replacement, 1.0 / 60.0);
	CHECK(Engine->IsPlaying(Copy));
}

TEST_CASE_FIXTURE(FAudioFixture, "Pausing a source holds its playback position until it is resumed")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 48000));
	Update();
	Render(*Engine, 4800);
	const double Position = Engine->GetPlaybackPosition(Entity);
	CHECK(Position == doctest::Approx(0.1).epsilon(0.01));

	Engine->SetPaused(Entity, true);
	CHECK(Engine->IsPaused(Entity));
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(IsSilent(Render(*Engine, 4800)));
	Update();
	CHECK(Engine->IsPaused(Entity));
	CHECK(Engine->GetPlaybackPosition(Entity) == doctest::Approx(Position));

	Engine->SetPaused(Entity, false);
	CHECK(Engine->IsPlaying(Entity));
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.5f).epsilon(0.001));
	CHECK(Engine->GetPlaybackPosition(Entity) == doctest::Approx(0.2).epsilon(0.01));

	// Pausing something that is not playing is harmless.
	Engine->SetPaused(NullEntity, true);
	Engine->Stop(Entity);
	Engine->SetPaused(Entity, true);
	CHECK_FALSE(Engine->IsPaused(Entity));
}

TEST_CASE_FIXTURE(FAudioFixture, "While the game is paused, the sounds in its world wait where they are")
{
	const FSoundId Quiet = MakeConstantSound(*Engine, 0.25f, 48000);
	const FSoundId Loud = MakeConstantSound(*Engine, 0.5f, 48000);
	const auto UpdatePaused = [this]() { Engine->Update(Scene, 1.0 / 60.0, true); };
	const FEntity World = MakeSource(Loud);
	const FEntity Menu = MakeSource(Quiet);
	Source(Menu).bPlayWhenPaused = true;
	Update();
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.75f).epsilon(0.001));
	const double Position = Engine->GetPlaybackPosition(World);

	UpdatePaused();
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.25f).epsilon(0.001));
	CHECK(Engine->GetPlaybackPosition(World) == doctest::Approx(Position));
	CHECK(Engine->GetPlaybackPosition(Menu) == doctest::Approx(0.2).epsilon(0.01));
	// It still plays as far as the game is concerned, and is not paused by itself.
	CHECK(Engine->IsPlaying(World));
	CHECK_FALSE(Engine->IsPaused(World));

	// Sounds that start meanwhile wait too, but not those of the interface.
	const FSoundId Click = MakeConstantSound(*Engine, 0.125f, 4700);
	const FEntity Late = MakeSource(Loud);
	REQUIRE(Engine->PlayOneShotAt(Click, glm::vec3(0.0f)));
	REQUIRE(Engine->PlayOneShot(Click));
	UpdatePaused();
	CHECK(Engine->IsPlaying(Late));
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.375f).epsilon(0.001));
	UpdatePaused();
	CHECK(Engine->GetNumActiveVoices() == 4);

	// A source that is paused by itself stays so, and one may be set to play while the game is paused at any time.
	Engine->SetPaused(Late, true);
	Source(Menu).bPlayWhenPaused = false;
	Source(World).bPlayWhenPaused = true;
	UpdatePaused();
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.5f).epsilon(0.001));
	Update();
	CHECK(Engine->IsPaused(Late));
	Render(*Engine, 4800);
	Update();
	CHECK(Engine->GetNumActiveVoices() == 3);
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(0.75f).epsilon(0.001));
	Engine->SetPaused(Late, false);
	CHECK(Render(*Engine, 4800)[2000 * 2] == doctest::Approx(1.25f).epsilon(0.001));

	// Sounds of the next session play, however this one ended.
	UpdatePaused();
	Engine->Reset();
	REQUIRE(Engine->PlayOneShotAt(Loud, glm::vec3(0.0f)));
	Render(*Engine, WarmUpFrames);
	CHECK_FALSE(IsSilent(Render(*Engine, 512)));
}

TEST_CASE_FIXTURE(FAudioFixture, "A source resumed while the game is paused waits for the game")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 48000));
	Update();
	Engine->SetPaused(Entity, true);
	Engine->Update(Scene, 1.0 / 60.0, true);
	Engine->SetPaused(Entity, false);
	CHECK(Engine->IsPlaying(Entity));
	CHECK(IsSilent(Render(*Engine, 512)));
	Update();
	CHECK_FALSE(IsSilent(Render(*Engine, 512)));
}

TEST_CASE_FIXTURE(FAudioFixture, "Removing a source or destroying its entity stops the voice")
{
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, 48000);
	const FEntity Removed = MakeSource(Sound);
	const FEntity Destroyed = MakeSource(Sound);
	Update();
	CHECK(Engine->GetNumActiveVoices() == 2);

	Scene.GetRegistry().RemoveComponent<FAudioSourceComponent>(Removed);
	Scene.DestroyEntity(Destroyed);
	Update();
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK_FALSE(Engine->IsPlaying(Removed));
	CHECK_FALSE(Engine->IsPlaying(Destroyed));
	CHECK(IsSilent(Render(*Engine, 256)));

	// A component added again counts as new and plays on start again.
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Removed).SoundId = Sound;
	Scene.GetRegistry().GetComponent<FAudioSourceComponent>(Removed).bSpatial = false;
	Update();
	CHECK(Engine->IsPlaying(Removed));
}

TEST_CASE_FIXTURE(FAudioFixture, "Changing the sound of a playing source switches to the new sound")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.2f, 48000));
	Update();
	CHECK(Render(*Engine, 1024)[512 * 2] == doctest::Approx(0.2f).epsilon(0.001));

	Source(Entity).SoundId = MakeConstantSound(*Engine, 0.6f, 48000);
	Update();
	CHECK(Engine->IsPlaying(Entity));
	CHECK(Engine->GetNumActiveVoices() == 1);
	CHECK(Engine->GetPlaybackPosition(Entity) == 0.0);
	CHECK(Render(*Engine, 1024)[512 * 2] == doctest::Approx(0.6f).epsilon(0.001));
}

TEST_CASE_FIXTURE(FAudioFixture, "Source settings changed while playing take effect on the next update")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 480));
	Update();
	Source(Entity).Volume = 0.25f;
	Source(Entity).bLoop = true;
	Update();
	const std::vector<float> Out = Render(*Engine, 4800);
	CHECK(Out[4000 * 2] == doctest::Approx(0.125f).epsilon(0.001));
	CHECK(Engine->IsPlaying(Entity));
}

TEST_CASE_FIXTURE(FAudioFixture, "Spatial sources pan towards the side of the listener they are on")
{
	// No listener or camera: the listener is the world origin looking down -Z, so +X is to its right.
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 480), glm::vec3(2.0f, 0.0f, 0.0f), true);
	Source(Entity).bLoop = true;
	Update();
	const FLevels Right = MeasureSettledLevels(*Engine);
	CHECK(Right.Right > Right.Left * 1.5f);

	Transform(Entity).Position = glm::vec3(-2.0f, 0.0f, 0.0f);
	Update();
	const FLevels Left = MeasureSettledLevels(*Engine);
	CHECK(Left.Left > Left.Right * 1.5f);
	CHECK(Left.Left == doctest::Approx(Right.Right).epsilon(0.01));
}

TEST_CASE_FIXTURE(FAudioFixture, "Spatial sources get quieter with distance following their attenuation model")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 480), glm::vec3(0.0f, 0.0f, -1.0f), true);
	Source(Entity).bLoop = true;

	const auto LevelAt = [this, Entity](float Distance)
	{
		Transform(Entity).Position = glm::vec3(0.0f, 0.0f, -Distance);
		Update();
		const FLevels Levels = MeasureSettledLevels(*Engine);
		return Levels.Left + Levels.Right;
	};

	Update();
	const float Near = LevelAt(1.0f);
	CHECK(Near > 0.1f);
	// Inverse with rolloff 1: MinDistance / distance.
	CHECK(LevelAt(4.0f) / Near == doctest::Approx(0.25f).epsilon(0.02));
	// Nothing gets quieter beyond MaxDistance.
	Source(Entity).MaxDistance = 8.0f;
	CHECK(LevelAt(50.0f) / Near == doctest::Approx(0.125f).epsilon(0.02));

	Source(Entity).Attenuation = EAudioAttenuation::Linear;
	Source(Entity).MaxDistance = 11.0f;
	CHECK(LevelAt(6.0f) / Near == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(LevelAt(11.0f) / Near < 0.01f);

	Source(Entity).Attenuation = EAudioAttenuation::Exponential;
	Source(Entity).Rolloff = 2.0f;
	CHECK(LevelAt(2.0f) / Near == doctest::Approx(0.25f).epsilon(0.02));

	Source(Entity).Attenuation = EAudioAttenuation::None;
	CHECK(LevelAt(10.0f) / Near == doctest::Approx(1.0f).epsilon(0.02));
	// Without attenuation the sound is still positioned, and just as loud on its side at any distance.
	Transform(Entity).Position = glm::vec3(1.0f, 0.0f, 0.0f);
	Update();
	const FLevels PannedNear = MeasureSettledLevels(*Engine);
	Transform(Entity).Position = glm::vec3(10.0f, 0.0f, 0.0f);
	Update();
	const FLevels PannedFar = MeasureSettledLevels(*Engine);
	CHECK(PannedFar.Right > PannedFar.Left * 1.5f);
	CHECK(PannedFar.Right == doctest::Approx(PannedNear.Right).epsilon(0.02));
	CHECK(PannedFar.Left == doctest::Approx(PannedNear.Left).epsilon(0.02));
}

TEST_CASE_FIXTURE(FAudioFixture, "The listener component positions the ears, falling back to a camera")
{
	const FEntity Entity = MakeSource(MakeConstantSound(*Engine, 0.5f, 480), glm::vec3(5.0f, 0.0f, 0.0f), true);
	Source(Entity).bLoop = true;

	// A camera turned to face +Z has -X on its right, so a source at +X is on its left.
	const FEntity Camera = Scene.CreateEntity("Camera");
	Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	Transform(Camera).Rotation = glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
	Update();
	const FLevels FromCamera = MeasureSettledLevels(*Engine);
	CHECK(FromCamera.Left > FromCamera.Right * 1.5f);

	// The scene's active camera, such as the player's, comes before its first one: this one faces -Z.
	const FEntity Player = Scene.CreateEntity("Player");
	Scene.GetRegistry().AddComponent<FCameraComponent>(Player);
	Scene.SetActiveCamera(Player);
	Update();
	const FLevels FromPlayer = MeasureSettledLevels(*Engine);
	CHECK(FromPlayer.Right > FromPlayer.Left * 1.5f);
	Scene.SetActiveCamera(Camera);
	Update();
	const FLevels FromCameraAgain = MeasureSettledLevels(*Engine);
	CHECK(FromCameraAgain.Left > FromCameraAgain.Right * 1.5f);

	// An explicit listener wins over the camera: standing at x = 4 facing -Z, the source is 1 m to its right.
	const FEntity Listener = Scene.CreateEntity("Listener");
	Scene.GetRegistry().AddComponent<FAudioListenerComponent>(Listener);
	Transform(Listener).Position = glm::vec3(4.0f, 0.0f, 0.0f);
	Update();
	const FLevels FromListener = MeasureSettledLevels(*Engine);
	CHECK(FromListener.Right > FromListener.Left * 1.5f);
	// 1 m away instead of 5 m: louder, as the inverse falloff predicts.
	CHECK(FromListener.Left + FromListener.Right > (FromCamera.Left + FromCamera.Right) * 3.0f);
}

TEST_CASE("One-shots play once and free their voice")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FScene Scene;
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, 2400);

	REQUIRE(Engine->PlayOneShot(Sound, 0.5f));
	CHECK(Engine->GetNumActiveVoices() == 1);
	const std::vector<float> Out = Render(*Engine, 4800);
	CHECK(Out[1000 * 2] == doctest::Approx(0.25f).epsilon(0.001));
	CHECK(Out[1000 * 2 + 1] == doctest::Approx(0.25f).epsilon(0.001));
	CHECK(IsSilent(std::vector<float>(Out.begin() + 2500 * 2, Out.end())));
	Engine->Update(Scene, 0.0);
	CHECK(Engine->GetNumActiveVoices() == 0);

	REQUIRE(Engine->PlayOneShotAt(Sound, glm::vec3(3.0f, 0.0f, 0.0f)));
	Render(*Engine, 512);
	const FLevels Levels = MeasureLevels(Render(*Engine, 1024));
	CHECK(Levels.Right > Levels.Left * 1.5f);

	CHECK_FALSE(Engine->PlayOneShot(InvalidSoundId));
	CHECK_FALSE(Engine->PlayOneShotAt(Sound + 100, glm::vec3(0.0f)));
}

TEST_CASE("The voice limit caps simultaneous sounds and frees up as sounds finish")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine(2);
	FScene Scene;
	FLogCapture Log;
	const FSoundId Sound = MakeConstantSound(*Engine, 0.1f, 480);

	CHECK(Engine->PlayOneShot(Sound));
	CHECK(Engine->PlayOneShot(Sound));
	CHECK_FALSE(Engine->PlayOneShot(Sound));
	CHECK_FALSE(Engine->PlayOneShot(Sound));
	CHECK(Log.Messages.size() == 1);

	const FEntity Entity = Scene.CreateEntity("Source");
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Entity).SoundId = Sound;
	CHECK_FALSE(Engine->Play(Scene, Entity));

	Render(*Engine, 960);
	Engine->Update(Scene, 0.0);
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK(Engine->Play(Scene, Entity));
	CHECK(Engine->PlayOneShot(Sound));
	CHECK(Engine->GetNumActiveVoices() == 2);

	Engine->StopAll();
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK_FALSE(Engine->IsPlaying(Entity));
}

TEST_CASE("Master volume scales the whole mix and never goes negative")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	const FSoundId Sound = MakeConstantSound(*Engine, 0.8f, 48000);
	Engine->SetMasterVolume(0.5f);
	CHECK(Engine->GetMasterVolume() == doctest::Approx(0.5f));
	REQUIRE(Engine->PlayOneShot(Sound));
	CHECK(Render(*Engine, 1024)[512 * 2] == doctest::Approx(0.4f).epsilon(0.001));

	Engine->SetMasterVolume(-1.0f);
	CHECK(Engine->GetMasterVolume() == 0.0f);
	CHECK(IsSilent(Render(*Engine, 1024)));
}

TEST_CASE_FIXTURE(FAudioFixture, "Pitch and the sound's own sample rate change how long a sound plays")
{
	// 4800 frames at 48 kHz: 0.1 s. At pitch 2 it is done after 0.05 s.
	const FEntity Fast = MakeSource(MakeConstantSound(*Engine, 0.5f, 4800));
	Source(Fast).Pitch = 2.0f;
	// 2400 frames at 24 kHz: also 0.1 s, so at pitch 1 it plays for 4800 mixed frames.
	const FSoundId HalfRate = MakeConstantSound(*Engine, 0.5f, 2400, 24000);
	CHECK(Engine->GetSoundDuration(HalfRate) == doctest::Approx(0.1));
	const FEntity Slow = MakeSource(HalfRate);
	Update();

	Render(*Engine, 2600);
	CHECK_FALSE(Engine->IsPlaying(Fast));
	CHECK(Engine->IsPlaying(Slow));
	Render(*Engine, 2600);
	CHECK_FALSE(Engine->IsPlaying(Slow));

	// Nonsensical pitches are clamped instead of breaking the mixer.
	const FEntity Broken = MakeSource(MakeConstantSound(*Engine, 0.5f, 480));
	Source(Broken).Pitch = -3.0f;
	Source(Broken).MinDistance = -1.0f;
	Source(Broken).MaxDistance = -5.0f;
	Update();
	CHECK(Engine->IsPlaying(Broken));
	Render(*Engine, 256);
}

TEST_CASE_FIXTURE(FAudioFixture, "Unloading a sound stops every voice playing it")
{
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, 48000);
	const FSoundId Other = MakeConstantSound(*Engine, 0.25f, 48000);
	const FEntity Entity = MakeSource(Sound);
	Update();
	REQUIRE(Engine->PlayOneShot(Sound));
	REQUIRE(Engine->PlayOneShot(Other));
	CHECK(Engine->GetNumActiveVoices() == 3);

	Engine->UnloadSound(Sound);
	CHECK(Engine->GetNumActiveVoices() == 1);
	CHECK_FALSE(Engine->IsPlaying(Entity));
	CHECK(Render(*Engine, 1024)[512 * 2] == doctest::Approx(0.25f).epsilon(0.001));
	CHECK_FALSE(Engine->PlayOneShot(Sound));
	CHECK_FALSE(Engine->Play(Scene, Entity));
	Update();
	CHECK_FALSE(Engine->IsPlaying(Entity));
}

TEST_CASE_FIXTURE(FAudioFixture, "Play fails without a source component or a loaded sound")
{
	const FEntity Plain = Scene.CreateEntity("Plain");
	CHECK_FALSE(Engine->Play(Scene, Plain));
	CHECK_FALSE(Engine->Play(Scene, NullEntity));
	const FEntity NoSound = MakeSource(InvalidSoundId);
	CHECK_FALSE(Engine->Play(Scene, NoSound));
	Update();
	CHECK_FALSE(Engine->IsPlaying(NoSound));
	CHECK(Engine->GetNumActiveVoices() == 0);
	CHECK(Engine->GetPlaybackPosition(Plain) == 0.0);
}

TEST_CASE("RenderFrames needs a whole number of frames")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	std::vector<float> Odd(3);
	CHECK_THROWS([&] { Engine->RenderFrames(Odd); }());
	std::vector<float> Empty;
	Engine->RenderFrames(Empty);
}

TEST_CASE("An engine asked for a device plays through it or falls back to silent output that still advances")
{
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	std::unique_ptr<FAudioEngine> Engine = FAudioEngine::Create();
	FLog::SetSink(nullptr);
	REQUIRE(Engine != nullptr);
	CHECK(Engine->GetOutputMode() != EAudioOutputMode::Manual);
	CHECK(Engine->GetSampleRate() > 0);
	CHECK(Engine->GetNumChannels() > 0);

	std::vector<float> Buffer(64);
	CHECK_THROWS([&] { Engine->RenderFrames(Buffer); }());

	if (Engine->GetOutputMode() != EAudioOutputMode::Silent)
	{
		MESSAGE("An audio device is present - silent fallback not exercised");
		return;
	}

	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Source");
	FAudioSourceComponent& Source = Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Entity);
	Source.SoundId = MakeConstantSound(*Engine, 0.5f, Engine->GetSampleRate() / 10);
	Engine->Update(Scene, 0.0);
	CHECK(Engine->IsPlaying(Entity));
	Engine->Update(Scene, 0.05);
	CHECK(Engine->IsPlaying(Entity));
	Engine->Update(Scene, 0.06);
	CHECK_FALSE(Engine->IsPlaying(Entity));
	Engine->Update(Scene, 0.0);
	CHECK(Engine->GetNumActiveVoices() == 0);
}

TEST_CASE("The audio system updates the audio engine from the engine loop")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, 48000);

	FEngineLoop Loop;
	auto* System = static_cast<FAudioSystem*>(Loop.AddSystem(std::make_unique<FAudioSystem>(std::move(Engine))));
	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Source");
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Entity).SoundId = Sound;

	CHECK_FALSE(System->GetEngine().IsPlaying(Entity));
	Loop.Tick(Scene, 1.0 / 60.0);
	CHECK(System->GetEngine().IsPlaying(Entity));
	const FAudioSystem& ConstSystem = *System;
	CHECK(ConstSystem.GetEngine().GetNumActiveVoices() == 1);

	Loop.SetPaused(true);
	Loop.Tick(Scene, 1.0 / 60.0);
	CHECK(IsSilent(Render(System->GetEngine(), 512)));
	Loop.SetPaused(false);
	Loop.Tick(Scene, 1.0 / 60.0);
	CHECK_FALSE(IsSilent(Render(System->GetEngine(), 512)));
}

TEST_CASE("Audio assets load sound files through the asset manager once each")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FAssetManager Assets(PP_TEST_DATA_DIR);
	RegisterAudioAssets(Assets, *Engine);
	REQUIRE(Assets.HasLoader(EAssetType::Sound));

	const FSoundId Sound = Assets.Load(EAssetType::Sound, "Audio/Sine440Mono.ogg");
	REQUIRE(Sound != InvalidSoundId);
	CHECK(Engine->IsSoundLoaded(Sound));
	CHECK(Assets.Load(EAssetType::Sound, "Audio\\Sine440Mono.ogg") == Sound);
	CHECK(Engine->GetNumSounds() == 1);
	CHECK(Assets.GetAssetPath(EAssetType::Sound, Sound) == "Audio/Sine440Mono.ogg");

	// Another thread can do the slow part while this one plays.
	const std::function<FAssetFinisher()> Read = Assets.MakeReadTask(EAssetType::Sound, "Audio/Sine440Stereo.flac");
	REQUIRE(Read);
	FAssetFinisher Finish;
	std::thread Reader([&]() { Finish = Read(); });
	std::vector<float> Frames(512 * 2);
	Engine->RenderFrames(Frames);
	Reader.join();
	REQUIRE(Finish);
	CHECK(Engine->GetNumSounds() == 1);
	const FSoundId Second = Assets.Finish(EAssetType::Sound, "Audio/Sine440Stereo.flac", Finish);
	CHECK(Engine->GetNumSounds() == 2);
	CHECK(Engine->GetSoundDuration(Second) == doctest::Approx(Engine->GetSoundDuration(Sound)).epsilon(0.05));

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Assets.Load(EAssetType::Sound, "Audio/Missing.ogg") == InvalidSoundId);
	FLog::SetSink(nullptr);
	CHECK(Engine->GetNumSounds() == 2);
}

TEST_CASE("The audio engine works through the interface other modules use")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	const FSoundId Sound = MakeConstantSound(*Engine, 0.5f, SampleRate / 10);
	IAudioEngine& Audio = *Engine;
	CHECK(Audio.IsSoundLoaded(Sound));
	CHECK(Audio.GetSoundDuration(Sound) == doctest::Approx(0.1));

	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Source");
	Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Entity).SoundId = Sound;
	REQUIRE(Audio.Play(Scene, Entity));
	CHECK(Audio.IsPlaying(Entity));
	Audio.SetPaused(Entity, true);
	CHECK(Audio.IsPaused(Entity));
	Audio.Stop(Entity);
	CHECK_FALSE(Audio.IsPlaying(Entity));
	CHECK(Audio.GetPlaybackPosition(Entity) == 0.0);

	CHECK(Audio.PlayOneShot(Sound, 0.5f));
	CHECK(Audio.PlayOneShotAt(Sound, glm::vec3(1.0f, 0.0f, 0.0f)));
	CHECK(Engine->GetNumActiveVoices() == 2);
	Audio.SetMasterVolume(0.25f);
	CHECK(Audio.GetMasterVolume() == doctest::Approx(0.25f));
}
TEST_CASE("Each group of sounds has a volume of its own, which those that play follow")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	const FSoundId Sound = MakeConstantSound(*Engine, 0.1f, SampleRate);
	FScene Scene;
	const FEntity Music = Scene.CreateEntity("Music");
	FAudioSourceComponent& Source = Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Music);
	Source.SoundId = Sound;
	Source.Group = ESoundGroup::Music;
	Source.bSpatial = false;
	Source.Volume = 0.5f;
	Engine->Update(Scene, 0.0);
	REQUIRE(Engine->PlayOneShot(Sound));
	REQUIRE(Engine->PlayOneShot(Sound, 2.0f, ESoundGroup::Interface));
	Render(*Engine, 512);
	const auto GetLevel = [&Engine] { return MeasureLevels(Render(*Engine, 512)).Left; };
	CHECK(GetLevel() == doctest::Approx(0.05f + 0.1f + 0.2f));

	Engine->SetGroupVolume(ESoundGroup::Music, 0.0f);
	CHECK(GetLevel() == doctest::Approx(0.1f + 0.2f));
	Engine->SetGroupVolume(ESoundGroup::Interface, 0.5f);
	CHECK(GetLevel() == doctest::Approx(0.1f + 0.1f));
	Engine->SetGroupVolume(ESoundGroup::Effects, -3.0f);
	CHECK(Engine->GetGroupVolume(ESoundGroup::Effects) == 0.0f);
	CHECK(GetLevel() == doctest::Approx(0.1f));

	// A source that moves to another group has that one's volume, and a new scene changes none.
	Source.Group = ESoundGroup::Voice;
	Engine->Update(Scene, 0.0);
	CHECK(GetLevel() == doctest::Approx(0.05f + 0.1f));
	Engine->Reset();
	CHECK(Engine->GetGroupVolume(ESoundGroup::Interface) == 0.5f);
	Engine->SetMasterVolume(0.25f);
	Engine->ResetVolumes();
	CHECK(Engine->GetMasterVolume() == 1.0f);
	for (const ESoundGroup Group :
		 {ESoundGroup::Effects, ESoundGroup::Music, ESoundGroup::Voice, ESoundGroup::Interface})
	{
		CHECK(Engine->GetGroupVolume(Group) == 1.0f);
	}
}

TEST_CASE("Long files are decoded while they play, and sound the same")
{
	FAudioEngineDesc Desc;
	Desc.bUseDevice = false;
	Desc.SampleRate = SampleRate;
	Desc.NumChannels = 2;
	std::unique_ptr<FAudioEngine> Decoding = FAudioEngine::Create(Desc);
	Desc.StreamSeconds = 0.1;
	std::unique_ptr<FAudioEngine> Streaming = FAudioEngine::Create(Desc);
	REQUIRE((Decoding != nullptr && Streaming != nullptr));
	for (const char* File : {"Sine440Stereo.flac", "Sine440Mono.ogg", "Sine440Mono.mp3"})
	{
		CAPTURE(std::string(File));
		const std::filesystem::path Path = std::filesystem::path(PP_TEST_DATA_DIR) / "Audio" / File;
		const FSoundId Whole = Decoding->LoadSound(Path);
		const FSoundId Streamed = Streaming->LoadSound(Path);
		REQUIRE((Whole != InvalidSoundId && Streamed != InvalidSoundId));
		CHECK_FALSE(Decoding->IsSoundStreamed(Whole));
		CHECK(Streaming->IsSoundStreamed(Streamed));
		CHECK(Streaming->GetSoundDuration(Streamed) == doctest::Approx(Decoding->GetSoundDuration(Whole)));

		// Over and over, twice at a time.
		FScene Scene;
		const auto AddSource = [&Scene](float Pitch)
		{
			FAudioSourceComponent& Source =
				Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Scene.CreateEntity("Music"));
			Source.bSpatial = false;
			Source.bLoop = true;
			Source.Pitch = Pitch;
		};
		AddSource(1.0f);
		AddSource(1.5f);
		const auto Play = [&Scene](FAudioEngine& Engine, FSoundId Sound)
		{
			Scene.GetRegistry().ForEach<FAudioSourceComponent>([Sound](FEntity, FAudioSourceComponent& Source)
															   { Source.SoundId = Sound; });
			Engine.Reset();
			Engine.Update(Scene, 0.0);
			CHECK(Engine.GetNumActiveVoices() == 2);
			return Render(Engine, SampleRate);
		};
		const std::vector<float> Expected = Play(*Decoding, Whole);
		const std::vector<float> Actual = Play(*Streaming, Streamed);
		float Difference = 0.0f;
		for (size_t Index = 0; Index < Expected.size(); ++Index)
		{
			Difference = std::max(Difference, std::abs(Expected[Index] - Actual[Index]));
		}
		CHECK(Difference < 0.01f);
		CHECK(MeasureLevels(Actual).Left > 0.1f);

		Streaming->UnloadSound(Streamed);
		CHECK(Streaming->GetNumActiveVoices() == 0);
		CHECK_FALSE(Streaming->IsSoundStreamed(Streamed));
	}
}

TEST_CASE("Files of more than ten seconds are streamed, and end once")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	constexpr uint32 Rate = 8000;
	const auto Load = [&Engine](uint32 NumFrames)
	{ return Engine->LoadSoundFromMemory(EncodeWav16(std::vector<float>(NumFrames, 0.25f), 1, Rate)); };
	const FSoundId Short = Load(Rate * 10);
	const FSoundId Long = Load(Rate * 10 + 400);
	CHECK_FALSE(Engine->IsSoundStreamed(Short));
	CHECK(Engine->IsSoundStreamed(Long));
	CHECK(Engine->GetSoundDuration(Long) == doctest::Approx(10.05));

	FScene Scene;
	const FEntity Song = Scene.CreateEntity("Song");
	FAudioSourceComponent& Source = Scene.GetRegistry().AddComponent<FAudioSourceComponent>(Song);
	Source.SoundId = Long;
	Source.bSpatial = false;
	Engine->Update(Scene, 0.0);
	CHECK(MeasureLevels(Render(*Engine, SampleRate * 10)).Left == doctest::Approx(0.25f).epsilon(0.01));
	CHECK(Engine->IsPlaying(Song));
	CHECK(Engine->GetPlaybackPosition(Song) == doctest::Approx(10.0).epsilon(0.01));
	Render(*Engine, SampleRate);
	Engine->Update(Scene, 0.0);
	CHECK_FALSE(Engine->IsPlaying(Song));
	CHECK(Engine->GetNumActiveVoices() == 0);
}

TEST_CASE("Spatial sounds echo while the listener is in a reverb zone")
{
	std::unique_ptr<FAudioEngine> Engine = MakeManualEngine();
	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Ears = Scene.CreateEntity("Ears");
	Registry.AddComponent<FAudioListenerComponent>(Ears);
	const FEntity Cave = Scene.CreateEntity("Cave");
	Registry.GetComponent<FTransformComponent>(Cave).Position = glm::vec3(100.0f, 0.0f, 0.0f);
	FReverbZoneComponent& Zone = Registry.AddComponent<FReverbZoneComponent>(Cave);
	Zone.Size = glm::vec3(20.0f);
	Zone.Volume = 1.0f;
	Zone.DecayTime = 3.0f;
	Zone.BlendDistance = 4.0f;
	const FSoundId Click = MakeConstantSound(*Engine, 0.5f, SampleRate / 10);

	/** How loud it is shortly after a click next to the listener. */
	const auto GetEcho = [&](const glm::vec3& Listener, bool bSpatial, bool bReverb)
	{
		Engine->Reset();
		Registry.GetComponent<FTransformComponent>(Ears).Position = Listener;
		const FEntity Speaker = Scene.CreateEntity("Speaker");
		Scene.SetParent(Speaker, Ears);
		FAudioSourceComponent& Source = Registry.AddComponent<FAudioSourceComponent>(Speaker);
		Source.SoundId = Click;
		Source.bSpatial = bSpatial;
		Source.bReverb = bReverb;
		Engine->Update(Scene, 0.0);
		Render(*Engine, SampleRate / 4);
		Engine->Update(Scene, 0.0);
		CHECK(Engine->GetNumActiveVoices() == 0);
		Scene.DestroyEntity(Speaker);
		return MeasureLevels(Render(*Engine, SampleRate / 10)).Left;
	};
	const float Inside = GetEcho(glm::vec3(100.0f, 0.0f, 0.0f), true, true);
	CHECK(Inside > 0.005f);
	CHECK(GetEcho(glm::vec3(0.0f), true, true) == 0.0f);
	// Music and what says so has none, in the same place.
	CHECK(GetEcho(glm::vec3(100.0f, 0.0f, 0.0f), false, true) == 0.0f);
	CHECK(GetEcho(glm::vec3(100.0f, 0.0f, 0.0f), true, false) == 0.0f);
	// It fades away outside of the box.
	const float Near = GetEcho(glm::vec3(112.0f, 0.0f, 0.0f), true, true);
	CHECK(Near > Inside * 0.3f);
	CHECK(Near < Inside * 0.7f);
	CHECK(GetEcho(glm::vec3(114.5f, 0.0f, 0.0f), true, true) == 0.0f);

	// A dry room inside the cave is what is heard there.
	const FEntity Hut = Scene.CreateEntity("Hut");
	Scene.SetParent(Hut, Cave);
	FReverbZoneComponent& Small = Registry.AddComponent<FReverbZoneComponent>(Hut);
	Small.Size = glm::vec3(4.0f);
	Small.Volume = 0.0f;
	Small.BlendDistance = 0.0f;
	CHECK(GetEcho(glm::vec3(101.0f, 0.0f, 0.0f), true, true) == 0.0f);
	CHECK(GetEcho(glm::vec3(105.0f, 0.0f, 0.0f), true, true) == doctest::Approx(Inside).epsilon(0.1));
}
