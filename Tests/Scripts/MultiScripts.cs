using PolygonPounder;

namespace TestScripts;

/// <summary>Logs its lifecycle events as "EntityName ClassName Event", so tests can check their order.</summary>
public abstract class Recorder : Script
{
	protected override void OnStart() => Record(nameof(OnStart));

	protected override void OnUpdate(float deltaTime) => Record(nameof(OnUpdate));

	protected override void OnDestroy() => Record(nameof(OnDestroy));

	private void Record(string what) => Log.Info($"{Entity.Name} {GetType().Name} {what}");
}

/// <summary>A recorder.</summary>
public sealed class FirstRecorder : Recorder
{
}

/// <summary>Another recorder, to tell two scripts on one entity apart.</summary>
public sealed class SecondRecorder : Recorder
{
}

/// <summary>Hit points other scripts on the entity change.</summary>
public sealed class Health : Script
{
	public int Points = 10;
}

/// <summary>
/// On start, takes 3 points from the entity's Health script (listed after it, so this also shows that every script
/// exists before any starts) and names the entity "Health N" after the result, or "No health".
/// </summary>
public sealed class Damager : Script
{
	protected override void OnStart()
	{
		Health? health = Entity.GetScript<Health>();
		if (health == null)
		{
			Entity.Name = "No health";
			return;
		}
		health.Points -= 3;
		Entity.Name = $"Health {health.Points}";
	}
}

/// <summary>On its first update, replaces itself with a Counter, which starts in the next update.</summary>
public sealed class SelfReplacer : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		if (Entity.RemoveScript<SelfReplacer>())
		{
			Entity.AddScript<Counter>();
		}
	}

	protected override void OnDestroy() => Log.Info("SelfReplacer OnDestroy");
}
