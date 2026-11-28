using System;
using System.ComponentModel;
using PolygonPounder.Internal;

namespace PolygonPounder.Bindings;

/// <summary>
/// Property access for generated component classes: the engine's and those a game's binding generator writes
/// (RunScriptBindingTool). Scripts use the generated classes instead. Every member throws
/// <see cref="InvalidOperationException"/> for an invalid entity or a missing component, and
/// <see cref="ArgumentException"/> for a value the property rejects.
/// </summary>
[EditorBrowsable(EditorBrowsableState.Never)]
public static unsafe class ComponentAccess
{
	/// <summary>Reads a property stored exactly as <typeparamref name="T"/> (numbers, vectors, quaternions, enums).</summary>
	public static T Get<T>(Entity entity, ComponentType type, int property) where T : unmanaged
	{
		T value = default;
		Check(Native.Api.GetProperty(entity.Handle, type.TypeId, property, &value, sizeof(T)), entity, type);
		return value;
	}

	/// <summary>Writes a property stored exactly as <typeparamref name="T"/>.</summary>
	public static void Set<T>(Entity entity, ComponentType type, int property, T value) where T : unmanaged
	{
		Check(Native.Api.SetProperty(entity.Handle, type.TypeId, property, &value, sizeof(T)), entity, type);
	}

	/// <summary>Reads a bool property.</summary>
	public static bool GetBool(Entity entity, ComponentType type, int property)
	{
		return Get<byte>(entity, type, property) != 0;
	}

	/// <summary>Writes a bool property.</summary>
	public static void SetBool(Entity entity, ComponentType type, int property, bool value)
	{
		Set(entity, type, property, value ? (byte)1 : (byte)0);
	}

	/// <summary>Reads a string property.</summary>
	public static string GetString(Entity entity, ComponentType type, int property)
	{
		byte* data = null;
		int length = 0;
		Check(Native.Api.GetStringProperty(entity.Handle, type.TypeId, property, &data, &length), entity, type);
		return Utf8.Decode(data, length);
	}

	/// <summary>Writes a string property; null is rejected.</summary>
	public static void SetString(Entity entity, ComponentType type, int property, string value)
	{
		ArgumentNullException.ThrowIfNull(value);
		byte[] bytes = Utf8.Encode(value);
		fixed (byte* data = bytes)
		{
			Check(Native.Api.SetStringProperty(entity.Handle, type.TypeId, property, data, bytes.Length), entity, type);
		}
	}

	/// <summary>Reads an entity property.</summary>
	public static Entity GetEntity(Entity entity, ComponentType type, int property)
	{
		return new Entity(Get<ulong>(entity, type, property));
	}

	/// <summary>Writes an entity property.</summary>
	public static void SetEntity(Entity entity, ComponentType type, int property, Entity value)
	{
		Set(entity, type, property, value.Handle);
	}

	/// <summary>Reads an asset property holding assets of <paramref name="assetType"/>.</summary>
	public static Asset GetAsset(Entity entity, ComponentType type, int property, AssetType assetType)
	{
		return new Asset(assetType, Get<uint>(entity, type, property));
	}

	/// <summary>Writes an asset property; an asset of another type is rejected.</summary>
	public static void SetAsset(Entity entity, ComponentType type, int property, AssetType assetType, Asset value)
	{
		if (value.IsValid && value.Type != assetType)
		{
			throw new ArgumentException($"{type.Name} needs a {assetType} asset, not a {value.Type} asset");
		}
		Set(entity, type, property, value.Id);
	}

	private static void Check(int status, Entity entity, ComponentType type)
	{
		switch (status)
		{
			case NativeStatus.Ok:
				return;
			case NativeStatus.InvalidEntity:
				throw new InvalidOperationException(entity.IsNull
					? $"Cannot use the {type.Name} of a null entity"
					: $"Cannot use the {type.Name}: the entity has been destroyed");
			case NativeStatus.MissingComponent:
				throw new InvalidOperationException($"{entity} has no {type.Name} component");
			default:
				throw new ArgumentException($"Invalid value for a {type.Name} property");
		}
	}
}
