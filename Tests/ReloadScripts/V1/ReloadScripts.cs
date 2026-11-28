using PolygonPounder;

namespace ReloadScripts;

/// <summary>
/// Version 1, before the hot reload. Every update it adds 1 to Value and names its entity
/// "V1 value V private P"; OnStart sets the private field to 70.
/// </summary>
public sealed class Reloadable : Script
{
	public int Value = 1;
	public float Speed = 1.5f;
	private int m_Private = 7;

	protected override void OnStart()
	{
		m_Private = 70;
		Log.Info("Reloadable V1 OnStart");
	}

	protected override void OnUpdate(float deltaTime)
	{
		Value += 1;
		Entity.Name = $"V1 value {Value} private {m_Private}";
	}

	protected override void OnDestroy() => Log.Info("Reloadable V1 OnDestroy");
}

/// <summary>
/// Only exists in version 1. On start it subscribes to an event of the runtime itself, which outlives the script
/// assemblies: the subscription keeps this assembly loaded after a reload, as a leaking game script would.
/// </summary>
public sealed class Leaker : Script
{
	protected override void OnStart() => System.AppDomain.CurrentDomain.ProcessExit += OnProcessExit;

	private static void OnProcessExit(object? sender, System.EventArgs arguments)
	{
	}
}

/// <summary>Only exists in version 1: after the reload its entity's script class is missing.</summary>
public sealed class Doomed : Script
{
	protected override void OnDestroy() => Log.Info("Doomed OnDestroy");
}
