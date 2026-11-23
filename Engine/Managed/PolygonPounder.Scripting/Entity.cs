using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Numerics;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>
/// A handle to an entity in the scene. Handles are small values: copy them freely and compare them with ==. A
/// handle to a destroyed entity stays invalid even if the engine reuses its slot, and <c>default(Entity)</c> is the
/// null entity.
/// </summary>
public readonly unsafe struct Entity : IEquatable<Entity>
{
	/// <summary>Native handle: generation in the high 32 bits, index plus one in the low 32 bits (0 is null).</summary>
	internal readonly ulong Handle;

	internal Entity(ulong handle)
	{
		Handle = handle;
	}

	/// <summary>The null entity.</summary>
	public static Entity Null => default;

	/// <summary>True for the null entity.</summary>
	public bool IsNull => Handle == 0;

	/// <summary>True if the entity exists (it is not null and has not been destroyed).</summary>
	public bool IsValid => Handle != 0 && Native.Api.IsEntityValid(Handle) != 0;

	/// <summary>The entity's name. Throws if the entity is not valid.</summary>
	public string Name
	{
		get
		{
			byte* data = null;
			int length = 0;
			ThrowIfFailed(Native.Api.GetEntityName(Handle, &data, &length));
			return Utf8.Decode(data, length);
		}
		set
		{
			ArgumentNullException.ThrowIfNull(value);
			byte[] bytes = Utf8.Encode(value);
			fixed (byte* data = bytes)
			{
				ThrowIfFailed(Native.Api.SetEntityName(Handle, data, bytes.Length));
			}
		}
	}

	/// <summary>
	/// The parent entity, or <see cref="Null"/> for a root. Setting it keeps the local transform; setting
	/// <see cref="Null"/> detaches. Throws if the change would make the entity its own ancestor.
	/// </summary>
	public Entity Parent
	{
		get
		{
			ThrowIfInvalid();
			return new Entity(Native.Api.GetParent(Handle));
		}
		set
		{
			int status = Native.Api.SetParent(Handle, value.Handle);
			if (status == NativeStatus.InvalidArgument)
			{
				throw new InvalidOperationException($"Making {value} the parent of {this} would create a cycle");
			}
			ThrowIfFailed(status);
		}
	}

	/// <summary>Number of direct children.</summary>
	public int ChildCount
	{
		get
		{
			int count = Native.Api.GetChildCount(Handle);
			ThrowIfFailed(count < 0 ? count : NativeStatus.Ok);
			return count;
		}
	}

	/// <summary>The direct child at <paramref name="index"/>, in order.</summary>
	public Entity GetChild(int index)
	{
		int count = ChildCount;
		if (index < 0 || index >= count)
		{
			throw new ArgumentOutOfRangeException(nameof(index), index, $"{this} has {count} children");
		}
		return new Entity(Native.Api.GetChild(Handle, index));
	}

	/// <summary>The direct children, in order (a snapshot).</summary>
	public IReadOnlyList<Entity> Children
	{
		get
		{
			int count = ChildCount;
			var children = new Entity[count];
			for (int index = 0; index < count; ++index)
			{
				children[index] = new Entity(Native.Api.GetChild(Handle, index));
			}
			return children;
		}
	}

	/// <summary>Local to world transform (System.Numerics row vector convention: translation in M41..M43).</summary>
	public Matrix4x4 WorldMatrix
	{
		get
		{
			Matrix4x4 matrix = default;
			// glm stores column vectors column by column, which is exactly this layout of the transposed matrix.
			ThrowIfFailed(Native.Api.GetWorldMatrix(Handle, (float*)&matrix));
			return matrix;
		}
	}

	/// <summary>Position in world space.</summary>
	public Vector3 WorldPosition => WorldMatrix.Translation;

	/// <summary>The entity's transform (every scene entity has one).</summary>
	public Transform Transform => GetComponent<Transform>();

	/// <summary>True if the entity has a <typeparamref name="T"/>; false for invalid entities.</summary>
	public bool HasComponent<T>() where T : class, IComponent<T>
	{
		return Native.Api.HasComponent(Handle, T.ComponentType.TypeId) == 1;
	}

	/// <summary>The entity's <typeparamref name="T"/>. Throws if it has none or the entity is not valid.</summary>
	public T GetComponent<T>() where T : class, IComponent<T>
	{
		int status = Native.Api.HasComponent(Handle, T.ComponentType.TypeId);
		if (status == 0)
		{
			throw new InvalidOperationException($"{this} has no {T.ComponentType.Name} component");
		}
		ThrowIfFailed(status < 0 ? status : NativeStatus.Ok);
		return T.FromEntity(this);
	}

	/// <summary>Gets the entity's <typeparamref name="T"/> if it has one; null otherwise.</summary>
	public bool TryGetComponent<T>([NotNullWhen(true)] out T? component) where T : class, IComponent<T>
	{
		component = HasComponent<T>() ? T.FromEntity(this) : null;
		return component != null;
	}

	/// <summary>Adds a <typeparamref name="T"/> with default values, or returns the existing one.</summary>
	public T AddComponent<T>() where T : class, IComponent<T>
	{
		ThrowIfFailed(Native.Api.AddComponent(Handle, T.ComponentType.TypeId));
		return T.FromEntity(this);
	}

	/// <summary>Removes the entity's <typeparamref name="T"/> if it has one. The Transform cannot be removed.</summary>
	public void RemoveComponent<T>() where T : class, IComponent<T>
	{
		int status = Native.Api.RemoveComponent(Handle, T.ComponentType.TypeId);
		if (status == NativeStatus.InvalidArgument)
		{
			throw new InvalidOperationException($"The {T.ComponentType.Name} component cannot be removed");
		}
		ThrowIfFailed(status);
	}

	/// <summary>Destroys the entity and all of its descendants. Does nothing if it is not valid.</summary>
	public void Destroy()
	{
		if (Handle != 0)
		{
			Native.Api.DestroyEntity(Handle);
		}
	}

	/// <inheritdoc/>
	public bool Equals(Entity other) => Handle == other.Handle;

	/// <inheritdoc/>
	public override bool Equals(object? obj) => obj is Entity other && Equals(other);

	/// <inheritdoc/>
	public override int GetHashCode() => Handle.GetHashCode();

	/// <summary>Compares handles.</summary>
	public static bool operator ==(Entity left, Entity right) => left.Handle == right.Handle;

	/// <summary>Compares handles.</summary>
	public static bool operator !=(Entity left, Entity right) => left.Handle != right.Handle;

	/// <inheritdoc/>
	public override string ToString()
	{
		if (IsNull)
		{
			return "Entity (null)";
		}
		return IsValid ? $"Entity '{Name}'" : "Entity (destroyed)";
	}

	private void ThrowIfInvalid()
	{
		if (!IsValid)
		{
			ThrowIfFailed(NativeStatus.InvalidEntity);
		}
	}

	private void ThrowIfFailed(int status)
	{
		switch (status)
		{
			case NativeStatus.Ok:
				return;
			case NativeStatus.InvalidEntity:
				throw new InvalidOperationException(IsNull ? "The entity is null" : "The entity has been destroyed");
			default:
				throw new ArgumentException($"Invalid argument for {this}");
		}
	}
}
