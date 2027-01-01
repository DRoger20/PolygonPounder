using System;
using System.Numerics;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>
/// Plays sounds through the engine's audio engine: an entity's AudioSource component (its settings, such as volume,
/// looping and 3D placement, come from the component) or fire-and-forget one-shots. Every member throws
/// <see cref="InvalidOperationException"/> if the game runs without audio.
/// </summary>
public static unsafe class Audio
{
	private const int ActionPlay = 0;
	private const int ActionStop = 1;
	private const int ActionPause = 2;
	private const int ActionResume = 3;
	private const int PlayFailed = 1;

	/// <summary>Linear gain applied to the whole mix: 1 is unchanged, 0 is silent. Must be finite and not negative.</summary>
	public static float MasterVolume
	{
		get
		{
			float volume = 0;
			ThrowIfFailed(Native.Api.GetMasterVolume(&volume), "read the master volume");
			return volume;
		}
		set
		{
			if (!float.IsFinite(value) || value < 0)
			{
				throw new ArgumentOutOfRangeException(nameof(value), value, "Volumes are finite and not negative");
			}
			ThrowIfFailed(Native.Api.SetMasterVolume(value), "set the master volume");
		}
	}

	/// <summary>
	/// Plays the entity's AudioSource from the start, restarting it if it is playing. Returns false if it cannot start:
	/// its sound is not loaded, or every voice is busy. Throws if the entity is not valid or has no AudioSource.
	/// </summary>
	public static bool Play(Entity entity) => Control(entity, ActionPlay, "play") != PlayFailed;

	/// <summary>Stops the entity's AudioSource. Does nothing if it is not playing.</summary>
	public static void Stop(Entity entity) => Control(entity, ActionStop, "stop");

	/// <summary>Pauses the entity's AudioSource, keeping its position. Does nothing if it is not playing.</summary>
	public static void Pause(Entity entity) => Control(entity, ActionPause, "pause");

	/// <summary>Resumes a paused AudioSource where it stopped. Does nothing if it is not paused.</summary>
	public static void Resume(Entity entity) => Control(entity, ActionResume, "resume");

	/// <summary>True while the entity's AudioSource is producing sound (started, not paused, not finished).</summary>
	public static bool IsPlaying(Entity entity) => GetState(entity, out _, out _);

	/// <summary>True while the entity's AudioSource is paused.</summary>
	public static bool IsPaused(Entity entity)
	{
		GetState(entity, out bool paused, out _);
		return paused;
	}

	/// <summary>
	/// Seconds into its sound the entity's AudioSource has played (wrapping around when it loops), or 0 when stopped.
	/// </summary>
	public static double GetPlaybackPosition(Entity entity)
	{
		GetState(entity, out _, out double position);
		return position;
	}

	/// <summary>
	/// Plays a sound once at the given volume, neither attenuated nor panned (user interface sounds, music stings),
	/// also while the game is paused. Returns false if it cannot play: no sound, or every voice is busy.
	/// </summary>
	public static bool PlayOneShot(Asset sound, float volume = 1, SoundGroup group = SoundGroup.Effects) =>
		PlayOneShot(sound, null, volume, group);

	/// <summary>
	/// Plays a sound once at a fixed world position, attenuated and panned with the default AudioSource distance
	/// settings. Returns false if it cannot play: no sound, or every voice is busy.
	/// </summary>
	public static bool PlayOneShotAt(Asset sound, Vector3 position, float volume = 1,
		SoundGroup group = SoundGroup.Effects) => PlayOneShot(sound, &position, volume, group);

	/// <summary>
	/// How loud the sounds of a group are, those that play too: the volumes of an options menu. 1 when the game starts;
	/// they last from scene to scene.
	/// </summary>
	public static float GetGroupVolume(SoundGroup group)
	{
		float volume = 0;
		ThrowIfFailed(Native.Api.GetGroupVolume((int)group, &volume), $"read the volume of {group}");
		return volume;
	}

	/// <summary>Sets how loud the sounds of a group are; see <see cref="GetGroupVolume"/>.</summary>
	public static void SetGroupVolume(SoundGroup group, float volume) =>
		ThrowIfFailed(Native.Api.SetGroupVolume((int)group, volume), $"set the volume of {group} to {volume}");

	/// <summary>The length of a loaded sound in seconds at normal pitch.</summary>
	public static double GetDuration(Asset sound)
	{
		ThrowIfNotSound(sound);
		double seconds = 0;
		int status = Native.Api.GetSoundDuration(sound.Id, &seconds);
		if (status == NativeStatus.InvalidArgument)
		{
			ThrowIfNoAudio("get the duration of " + sound);
			throw new ArgumentException($"{sound} is not a loaded sound", nameof(sound));
		}
		return seconds;
	}

	private static bool PlayOneShot(Asset sound, Vector3* position, float volume, SoundGroup group)
	{
		ThrowIfNotSound(sound);
		if (!float.IsFinite(volume) || volume < 0)
		{
			throw new ArgumentOutOfRangeException(nameof(volume), volume, "Volumes are finite and not negative");
		}
		if (position != null && !(float.IsFinite(position->X) && float.IsFinite(position->Y) &&
			float.IsFinite(position->Z)))
		{
			throw new ArgumentException($"Cannot play {sound} at {*position}: positions must be finite",
				nameof(position));
		}
		int result = Native.Api.PlayOneShot(sound.IsValid ? sound.Id : uint.MaxValue, volume, (int)group,
			(float*)position);
		ThrowIfFailed(result, "play " + sound);
		return result == 1;
	}

	private static int Control(Entity entity, int action, string what)
	{
		int status = Native.Api.ControlAudioSource(entity.Handle, action);
		ThrowIfSourceFailed(status, entity, what);
		return status;
	}

	private static bool GetState(Entity entity, out bool paused, out double position)
	{
		byte playing = 0;
		byte pausedFlag = 0;
		double seconds = 0;
		ThrowIfSourceFailed(Native.Api.GetAudioSourceState(entity.Handle, &playing, &pausedFlag, &seconds), entity,
			"query");
		paused = pausedFlag != 0;
		position = seconds;
		return playing != 0;
	}

	private static void ThrowIfSourceFailed(int status, Entity entity, string what)
	{
		switch (status)
		{
			case NativeStatus.InvalidEntity:
				throw new InvalidOperationException($"Cannot {what} the audio of {entity}: it is not a valid entity");
			case NativeStatus.MissingComponent:
				throw new InvalidOperationException($"Cannot {what} the audio of {entity}: it has no AudioSource");
			default:
				ThrowIfFailed(status, $"{what} the audio of {entity}");
				break;
		}
	}

	private static void ThrowIfNotSound(Asset sound)
	{
		if (sound.IsValid && sound.Type != AssetType.Sound)
		{
			throw new ArgumentException($"{sound} is not a sound", nameof(sound));
		}
	}

	private static void ThrowIfFailed(int status, string what)
	{
		if (status == NativeStatus.InvalidArgument)
		{
			ThrowIfNoAudio(what);
			throw new ArgumentException($"Cannot {what}: an argument is not valid");
		}
	}

	private static void ThrowIfNoAudio(string what)
	{
		float volume = 0;
		if (Native.Api.GetMasterVolume(&volume) == NativeStatus.InvalidArgument)
		{
			throw new InvalidOperationException($"Cannot {what}: the game runs without audio");
		}
	}
}
