using System;
using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// Remote control for the native audio tests. Every update it treats its entity's name as a command, runs it through
/// the Audio class, and renames the entity "Command -> result; playing P paused Q", where P and Q describe its own
/// AudioSource. Commands: Play, Pause, Resume, Stop, Position, OneShot, OneShotAt, Duration and Volume; the sound of
/// the one-shot commands is "Audio/Sine440Stereo.flac". Names that are not commands are left alone.
/// </summary>
public sealed class AudioRemote : Script
{
	private const string SoundPath = "Audio/Sine440Stereo.flac";

	protected override void OnUpdate(float deltaTime)
	{
		string command = Entity.Name;
		string? result = command switch
		{
			"Play" => Audio.Play(Entity).ToString(),
			"Pause" => Run(() => Audio.Pause(Entity)),
			"Resume" => Run(() => Audio.Resume(Entity)),
			"Stop" => Run(() => Audio.Stop(Entity)),
			"Position" => FormattableString.Invariant($"{Audio.GetPlaybackPosition(Entity):F2}"),
			"OneShot" => Audio.PlayOneShot(Assets.Load(AssetType.Sound, SoundPath), 0.5f).ToString(),
			"OneShotAt" => Audio.PlayOneShotAt(Assets.Load(AssetType.Sound, SoundPath), new Vector3(1, 0, 0)).ToString(),
			"Duration" => FormattableString.Invariant($"{Audio.GetDuration(Assets.Load(AssetType.Sound, SoundPath)):F3}"),
			"Volume" => SetVolume(),
			_ => null,
		};
		if (result != null)
		{
			Entity.Name = $"{command} -> {result}; playing {Audio.IsPlaying(Entity)} paused {Audio.IsPaused(Entity)}";
		}
	}

	private static string Run(Action action)
	{
		action();
		return "done";
	}

	private static string SetVolume()
	{
		Audio.MasterVolume = 0.5f;
		return FormattableString.Invariant($"{Audio.MasterVolume}");
	}
}

/// <summary>Plays its entity's AudioSource on start: for an entity without one, Audio.Play throws.</summary>
public sealed class AudioStarter : Script
{
	protected override void OnStart() => Entity.Name = $"Started {Audio.Play(Entity)}";
}

/// <summary>Names its entity after what reading Audio.MasterVolume does: "Has audio" or the exception message.</summary>
public sealed class AudioAvailability : Script
{
	protected override void OnStart()
	{
		try
		{
			_ = Audio.MasterVolume;
			Entity.Name = "Has audio";
		}
		catch (InvalidOperationException exception)
		{
			Entity.Name = exception.Message;
		}
	}
}
