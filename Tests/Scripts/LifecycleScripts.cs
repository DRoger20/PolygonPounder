using System;
using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>Records its events in the transform: x counts updates, y fixed updates, z starts.</summary>
public sealed class Counter : Script
{
	private string m_Name = string.Empty;

	protected override void OnStart()
	{
		m_Name = Entity.Name;
		Transform transform = Transform;
		transform.Position = new Vector3(transform.Position.X, transform.Position.Y, transform.Position.Z + 1);
	}

	protected override void OnUpdate(float deltaTime)
	{
		Transform transform = Transform;
		transform.Position += new Vector3(1, 0, 0);
	}

	protected override void OnFixedUpdate(float deltaTime)
	{
		Transform transform = Transform;
		transform.Position += new Vector3(0, 1, 0);
	}

	/// <summary>The entity may be gone, so leave a marker entity behind instead.</summary>
	protected override void OnDestroy()
	{
		Scene.CreateEntity("Destroyed " + m_Name);
	}
}

/// <summary>Moves along +X at 2 m/s.</summary>
public sealed class Mover : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		Transform.Position += new Vector3(2 * deltaTime, 0, 0);
	}
}

/// <summary>Destroys its own entity on the first update, then touches it, which must throw (and be logged).</summary>
public sealed class SelfDestruct : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		Entity.Destroy();
		Transform.Position = Vector3.One;
	}
}

/// <summary>Throws from every event.</summary>
public sealed class Thrower : Script
{
	protected override void OnStart() => throw new InvalidOperationException("Start went wrong");

	protected override void OnUpdate(float deltaTime) => throw new InvalidOperationException("Update went wrong");
}

/// <summary>Spawns a prefab under itself and a plain child on start.</summary>
public sealed class Spawner : Script
{
	protected override void OnStart()
	{
		Entity crate = Scene.Instantiate("Prefabs/Crate.prefab.json", Entity);
		crate.Transform.Position = new Vector3(0, 5, 0);
		Entity child = Scene.CreateEntity("Spawned Child");
		child.Parent = Entity;
		child.AddComponent<MeshRenderer>().Mesh = Assets.Load(AssetType.Mesh, "builtin:Cube");
	}
}

/// <summary>Attaches a Counter script to a new entity at runtime.</summary>
public sealed class ScriptAttacher : Script
{
	protected override void OnStart()
	{
		Entity entity = Scene.CreateEntity("Attached");
		entity.AddScript<Counter>();
	}
}

/// <summary>Writes Time values into its transform so the native test can check them.</summary>
public sealed class TimeRecorder : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		Transform.Position = new Vector3(Time.DeltaTime, (float)Time.TotalTime, Time.FrameCount);
		Transform.Scale = new Vector3(Time.FixedDeltaTime, deltaTime, 1);
	}
}

/// <summary>Not a script: it does not derive from Script.</summary>
public sealed class NotAScript
{
}

/// <summary>Abstract scripts cannot be instantiated.</summary>
public abstract class AbstractScript : Script
{
}

/// <summary>Has no parameterless constructor.</summary>
public sealed class NeedsArguments : Script
{
	public NeedsArguments(int value)
	{
		_ = value;
	}
}

/// <summary>Its constructor throws.</summary>
public sealed class ThrowingConstructor : Script
{
	public ThrowingConstructor() => throw new InvalidOperationException("Constructor went wrong");
}

/// <summary>Quits in every update: names its entity "Quit", or "Nobody to quit" when nothing runs the game.</summary>
public sealed class QuitGame : Script
{
	protected override void OnUpdate(float deltaTime) => Entity.Name = Application.Quit() ? "Quit" : "Nobody to quit";
}
