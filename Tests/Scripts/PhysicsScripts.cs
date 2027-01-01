using System;
using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// On start: casts a ray straight down, ignoring itself, and counts the colliders within 1 m of the origin, then
/// names its entity after the results ("Hit Ground normal 1 at y = 0 True; near 1"); pushes itself along +Z with an
/// impulse of 2 and halves gravity.
/// </summary>
public sealed class PhysicsProbe : Script
{
	protected override void OnStart()
	{
		string hit = Physics.Raycast(Entity.WorldPosition, -Vector3.UnitY, 100, out RaycastHit result, Entity)
			? FormattableString.Invariant(
				$"Hit {result.Entity.Name} normal {result.Normal.Y:F0} at y = 0 {MathF.Abs(result.Position.Y) < 1e-3f}")
			: "Missed";
		Entity.Name = $"{hit}; near {Physics.OverlapSphere(Vector3.Zero, 1).Length}";
		Physics.AddImpulse(Entity, new Vector3(0, 0, 2));
		Physics.Gravity /= 2;
	}
}

/// <summary>Logs every collision callback as "Name Callback OtherName" for the native test to count.</summary>
public sealed class CollisionLogger : Script
{
	protected override void OnCollisionEnter(Entity other) => Report(nameof(OnCollisionEnter), other);

	protected override void OnCollisionExit(Entity other) => Report(nameof(OnCollisionExit), other);

	protected override void OnTriggerEnter(Entity other) => Report(nameof(OnTriggerEnter), other);

	protected override void OnTriggerExit(Entity other) => Report(nameof(OnTriggerExit), other);

	private void Report(string callback, Entity other)
	{
		Log.Info($"{Entity.Name} {callback} {(other.IsValid ? other.Name : "(destroyed)")}");
	}
}

/// <summary>Names its entity after how it was hit, and after a joint that broke.</summary>
public sealed class ImpactReader : Script
{
	protected override void OnCollisionEnter(Collision collision)
	{
		Entity.Name = FormattableString.Invariant(
			$"{collision.ColliderEntity.Name} hit {collision.Other.Name}'s {collision.OtherColliderEntity.Name} at ") +
			FormattableString.Invariant(
				$"{collision.Position.Y:F1}, {collision.Normal.Y:F0} with {collision.Speed:F0} and {collision.Impulse:F0}");
	}

	protected override void OnJointBroken(Entity joint)
	{
		var broken = joint.GetComponent<Joint>()!;
		Entity.Name = $"{Entity.Name}, broken {broken.Broken}";
		broken.BreakForce = 0;
		broken.Broken = false;
	}
}

/// <summary>Names its entity after the animation events it hears of, and plays and stops a layer.</summary>
public sealed class AnimationListener : Script
{
	public Asset Wave;

	protected override void OnStart()
	{
		if (Entity.HasComponent<AnimationLayer>())
		{
			Entity.GetComponent<AnimationLayer>().Play(Wave);
		}
	}

	protected override void OnAnimationEvent(string name, Entity model)
	{
		Entity.Name += $", {name} from {model.Name}";
		if (name == "Stop")
		{
			model.GetComponent<AnimationLayer>().Stop();
			throw new InvalidOperationException("Stopped");
		}
	}
}

/// <summary>Destroys every entity that touches it.</summary>
public sealed class Destroyer : Script
{
	protected override void OnCollisionEnter(Entity other) => other.Destroy();
}

/// <summary>Throws when it touches something, and counts its updates in Transform.Scale.X afterwards.</summary>
public sealed class CollisionThrower : Script
{
	protected override void OnCollisionEnter(Entity other) =>
		throw new InvalidOperationException("Collision went wrong");

	protected override void OnUpdate(float deltaTime) => Transform.Scale += Vector3.UnitX;
}

/// <summary>Names its entity after what reading Physics.Gravity does: "Has physics" or the exception message.</summary>
public sealed class PhysicsAvailability : Script
{
	protected override void OnStart()
	{
		try
		{
			_ = Physics.Gravity;
			Entity.Name = "Has physics";
		}
		catch (InvalidOperationException exception)
		{
			Entity.Name = exception.Message;
		}
	}
}

/// <summary>
/// Walks along +X at 3 m/s and jumps once it has walked 1 m, then names its entity after what it lands on.
/// </summary>
public sealed class Runner : Script
{
	private Character character = null!;
	private bool jumped;
	private bool flying;

	protected override void OnStart()
	{
		character = Entity.GetComponent<Character>();
		character.Move = new Vector3(3, 0, 0);
	}

	protected override void OnFixedUpdate(float deltaTime)
	{
		if (!jumped && character.OnGround && Transform.Position.X > 1)
		{
			character.Velocity += new Vector3(0, 5, 0);
			jumped = true;
		}
		else if (jumped && !character.OnGround)
		{
			flying = true;
		}
		else if (flying)
		{
			Entity.Name = $"Landed on {character.Ground.Name}";
		}
	}
}

/// <summary>Hangs its door on the entity "Frame" and opens it to a right angle, then reports that in its name.</summary>
public sealed class DoorOpener : Script
{
	private Joint hinge = null!;

	protected override void OnStart()
	{
		hinge = Entity.AddComponent<Joint>();
		hinge.Type = JointType.Hinge;
		hinge.Connected = Scene.FindEntity("Frame");
		hinge.Anchor = new Vector3(-0.5f, 0, 0);
		hinge.Limits = true;
		hinge.LimitMax = 90;
		hinge.Motor = true;
		hinge.MotorSpeed = 180;
	}

	protected override void OnFixedUpdate(float deltaTime)
	{
		if (hinge.Position > 89)
		{
			Entity.Name = "Open";
		}
	}
}
