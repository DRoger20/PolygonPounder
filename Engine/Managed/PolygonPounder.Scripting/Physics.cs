using System;
using System.Numerics;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>Where a ray hit a physics body.</summary>
public readonly struct RaycastHit
{
	internal RaycastHit(Entity entity, Entity colliderEntity, Vector3 position, Vector3 normal, float distance)
	{
		Entity = entity;
		ColliderEntity = colliderEntity;
		Position = position;
		Normal = normal;
		Distance = distance;
	}

	/// <summary>The entity whose body was hit.</summary>
	public Entity Entity { get; }

	/// <summary>
	/// The entity whose collider it is: <see cref="Entity"/>, or one below it whose collider is a part of its body.
	/// </summary>
	public Entity ColliderEntity { get; }

	/// <summary>The hit point in world space.</summary>
	public Vector3 Position { get; }

	/// <summary>The surface normal at the hit point, in world space.</summary>
	public Vector3 Normal { get; }

	/// <summary>Distance in metres from the ray's origin to the hit point.</summary>
	public float Distance { get; }
}

/// <summary>How two solid bodies met: see <see cref="Script.OnCollisionEnter(Collision)"/>.</summary>
public readonly struct Collision
{
	internal Collision(Entity other, Entity colliderEntity, Entity otherColliderEntity, Vector3 position,
		Vector3 normal, float speed, float impulse)
	{
		Other = other;
		ColliderEntity = colliderEntity;
		OtherColliderEntity = otherColliderEntity;
		Position = position;
		Normal = normal;
		Speed = speed;
		Impulse = impulse;
	}

	/// <summary>The entity touched.</summary>
	public Entity Other { get; }

	/// <summary>
	/// The entity with the collider of this body that was touched: the script's own, or one below it whose collider is
	/// a part of its body.
	/// </summary>
	public Entity ColliderEntity { get; }

	/// <summary>The same of the other body: <see cref="Other"/>, or an entity below it.</summary>
	public Entity OtherColliderEntity { get; }

	/// <summary>Where they met, in world space.</summary>
	public Vector3 Position { get; }

	/// <summary>Points from the other entity's surface to this one.</summary>
	public Vector3 Normal { get; }

	/// <summary>How fast they came together there, in metres per second along <see cref="Normal"/>.</summary>
	public float Speed { get; }

	/// <summary>How hard that was, in newton seconds: the change of momentum that stopped them.</summary>
	public float Impulse { get; }
}

/// <summary>
/// Queries and forces on the physics world. Entities with a Collider have a body there, which moves with a RigidBody or
/// a Character component; one added this frame gets its body in the next physics step. Every member throws
/// <see cref="InvalidOperationException"/> if the game runs without physics, and <see cref="ArgumentException"/> for
/// values that are not finite.
/// </summary>
public static unsafe class Physics
{
	private const int KindForce = 0;
	private const int KindImpulse = 1;
	private const int KindTorque = 2;
	private const int KindAngularImpulse = 3;

	/// <summary>The layers mask with every layer in it, see <see cref="Collider.Layers"/>.</summary>
	public const uint AllLayers = uint.MaxValue;

	/// <summary>Gravity in metres per second squared, for every body (each scales it by its GravityScale).</summary>
	public static Vector3 Gravity
	{
		get
		{
			Vector3 gravity = default;
			ThrowIfFailed(Native.Api.GetGravity((float*)&gravity), "read gravity");
			return gravity;
		}
		set => ThrowIfFailed(Native.Api.SetGravity((float*)&value), "set gravity to " + value);
	}

	/// <summary>
	/// Finds the closest solid collider (triggers are ignored) along a ray. Returns false if nothing is hit within
	/// <paramref name="maxDistance"/>. Mesh colliders are hit from the front of their triangles only; the other shapes
	/// are solid, also for a ray that starts inside one.
	/// </summary>
	/// <param name="origin">Where the ray starts, in world space.</param>
	/// <param name="direction">Which way it points; any length except zero.</param>
	/// <param name="maxDistance">How far it reaches, in metres; not negative.</param>
	/// <param name="hit">The hit, if there is one.</param>
	/// <param name="ignore">An entity the ray passes through, such as the caster itself.</param>
	/// <param name="layers">The layers to look in, a bit for each; colliders in none of them are passed through.</param>
	public static bool Raycast(Vector3 origin, Vector3 direction, float maxDistance, out RaycastHit hit,
		Entity ignore = default, uint layers = AllLayers)
	{
		if (direction == Vector3.Zero)
		{
			throw new ArgumentException("A ray needs a direction", nameof(direction));
		}
		ulong* entities = stackalloc ulong[2];
		float* values = stackalloc float[7];
		int result = Native.Api.Raycast((float*)&origin, (float*)&direction, maxDistance, ignore.Handle, layers,
			entities, values);
		ThrowIfFailed(result, $"cast a ray from {origin} along {direction} up to {maxDistance} m");
		hit = result == 1
			? new RaycastHit(new Entity(entities[0]), new Entity(entities[1]),
				new Vector3(values[0], values[1], values[2]), new Vector3(values[3], values[4], values[5]), values[6])
			: default;
		return result == 1;
	}

	/// <summary>Every entity whose collider overlaps a sphere, triggers included, each once.</summary>
	/// <param name="center">The sphere's centre in world space.</param>
	/// <param name="radius">Its radius in metres; not negative.</param>
	/// <param name="layers">The layers to look in, a bit for each.</param>
	public static Entity[] OverlapSphere(Vector3 center, float radius, uint layers = AllLayers)
	{
		ulong* handles = null;
		int count = Native.Api.OverlapSphere((float*)&center, radius, layers, &handles);
		ThrowIfFailed(count, $"find overlaps of a sphere at {center} with radius {radius}");
		var entities = new Entity[count];
		for (int index = 0; index < count; ++index)
		{
			entities[index] = new Entity(handles[index]);
		}
		return entities;
	}

	/// <summary>Pushes a body with a force in newtons, at its centre of mass, during the next step.</summary>
	public static void AddForce(Entity entity, Vector3 force) => Apply(entity, KindForce, force, "a force");

	/// <summary>Changes a body's momentum at once by an impulse in newton seconds, at its centre of mass.</summary>
	public static void AddImpulse(Entity entity, Vector3 impulse) => Apply(entity, KindImpulse, impulse, "an impulse");

	/// <summary>Turns a body with a torque in newton metres during the next step. Characters do not turn.</summary>
	public static void AddTorque(Entity entity, Vector3 torque) => Apply(entity, KindTorque, torque, "a torque");

	/// <summary>Changes a body's angular momentum at once by an angular impulse.</summary>
	public static void AddAngularImpulse(Entity entity, Vector3 impulse) =>
		Apply(entity, KindAngularImpulse, impulse, "an angular impulse");

	private static void Apply(Entity entity, int kind, Vector3 vector, string what)
	{
		int status = Native.Api.AddForce(entity.Handle, kind, (float*)&vector);
		switch (status)
		{
			case NativeStatus.InvalidEntity:
				throw new InvalidOperationException($"Cannot apply {what} to {entity}: it is not a valid entity");
			case NativeStatus.MissingComponent:
				throw new InvalidOperationException(
					$"Cannot apply {what} to {entity}: it has no physics body that this moves (it needs a Collider " +
					"and a dynamic RigidBody, or a Character, which torques do not turn, and gets its body in the next " +
					"physics step)");
			default:
				ThrowIfFailed(status, $"apply {what} {vector} to {entity}");
				break;
		}
	}

	private static void ThrowIfFailed(int status, string what)
	{
		if (status != NativeStatus.InvalidArgument)
		{
			return;
		}
		float* probe = stackalloc float[3];
		if (Native.Api.GetGravity(probe) == NativeStatus.InvalidArgument)
		{
			throw new InvalidOperationException($"Cannot {what}: the game runs without a physics world");
		}
		throw new ArgumentException($"Cannot {what}: every value must be finite, and distances and radii not negative");
	}
}
