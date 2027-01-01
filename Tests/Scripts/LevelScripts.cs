using System;
using System.Collections.Generic;
using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// Goes to the scene Two.json with N, to a broken one with B and to a missing one with M, starts anew with R, saves with
/// S and logs what was saved with L. It counts the scenes in a static member, which all of them share.
/// </summary>
public sealed class LevelRunner : Script
{
	private static int s_Levels;
	private static Entity s_Kept;

	protected override void OnStart()
	{
		++s_Levels;
		Log.Info($"{Scene.Path} starts as level {s_Levels}, kept entity {(s_Kept.IsValid ? "valid" : "gone")}");
		s_Kept = Entity;
	}

	protected override void OnUpdate(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.N))
		{
			Log.Info($"Next: {Scene.Load("Two.json")}");
		}
		if (Input.WasKeyPressed(Key.P))
		{
			Log.Info($"Preload: {Scene.Preload("Two.json")}, {Scene.GetPreloadProgress("Two.json")}, {Scene.LoadingProgress}");
		}
		if (Input.WasKeyPressed(Key.B))
		{
			Scene.Load("Broken.json");
		}
		if (Input.WasKeyPressed(Key.M))
		{
			Log.Info($"Missing: {Scene.Load("Missing.json")}");
		}
		if (Input.WasKeyPressed(Key.R))
		{
			Scene.Restart();
		}
		if (Input.WasKeyPressed(Key.S))
		{
			SaveGame.Save("Slot 1", new Progress { Level = Scene.Path, Coins = s_Levels });
		}
		if (Input.WasKeyPressed(Key.L))
		{
			Progress? progress = SaveGame.Load<Progress>("Slot 1");
			Log.Info(progress == null ? "Nothing saved" : $"Saved: {progress.Coins} in {progress.Level}");
		}
	}

	protected override void OnDestroy() => Log.Info($"{Scene.Path} ends, too late to load: {Scene.Load("Two.json")}");
}

/// <summary>What is in a loading scene: it says how far the next one is, whenever that changes.</summary>
public sealed class LoadingScreen : Script
{
	private float _last = -1.0f;

	protected override void OnUpdate(float deltaTime)
	{
		if (Scene.LoadingProgress != _last)
		{
			_last = Scene.LoadingProgress;
			Log.Info("Loading");
		}
	}

	protected override void OnDestroy() => Log.Info($"Loaded: {_last is > 0.0f and < 1.0f}");
}

/// <summary>What a game may save: something of every type that can be.</summary>
public class Progress
{
	public enum Difficulty
	{
		Easy,
		Hard,
	}

	public struct Door
	{
		public string Name;
		public bool Open;
	}

	public class Item
	{
		public string Name { get; set; } = "Thing";
		public int Count = 1;
	}

	public string Level = "Start";
	public string? Note;
	public int Coins = 1;
	public bool Won;
	public sbyte Small;
	public byte Tiny;
	public short Short;
	public ushort UShort;
	public uint UInt;
	public long Long;
	public ulong ULong;
	public float Health = 100;
	public double Precise;
	public decimal Money;
	public int? Best;
	public float? Record = 3;
	public Difficulty Mode;
	public Vector2 Map;
	public Vector3 Place;
	public Vector4 Color;
	public Quaternion Facing = Quaternion.Identity;
	public Asset Hat;
	public Asset NoHat;
	public int[] Times = Array.Empty<int>();
	public List<string> Names = new();
	public List<Door> Doors = new();
	public Dictionary<string, Item> Bag = new();
	public List<List<int>> Grid = new();
	public Item? Hand;
	public Door Front;

	/// <summary>Not saved: neither of these can be set from outside.</summary>
	public readonly int Fixed = 5;
	public int Total => Coins * 2;
	public int Hidden { get; private set; } = 6;

	public void Hide(int value) => Hidden = value;
}

/// <summary>Loads the game in the slot "Old" and logs what of it fits.</summary>
public sealed class OldSaveLoader : Script
{
	protected override void OnStart()
	{
		Progress? progress = SaveGame.Load<Progress>("Old");
		if (progress == null)
		{
			Log.Info("Old: nothing");
			return;
		}
		Log.Info($"Old: {progress.Coins} {progress.Health} {progress.Mode} {progress.Times.Length} " +
				 $"{progress.Names.Count} {progress.Bag.Count} {progress.Doors.Count} {progress.Level} {progress.Hidden}");
	}
}
