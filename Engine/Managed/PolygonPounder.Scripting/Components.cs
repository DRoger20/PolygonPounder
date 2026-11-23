using System;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>
/// A component type that scripts can use. Every engine component (Transform, RigidBody, ...) is generated from the
/// engine's reflected types and implements this interface. A component object is a lightweight view of the data on
/// its entity: reading or writing a property reads or writes the engine's copy directly, so views of the same
/// component are interchangeable (and equal).
/// </summary>
public interface IComponent<TSelf> where TSelf : class, IComponent<TSelf>
{
	/// <summary>The engine type this wraps.</summary>
	static abstract ComponentType ComponentType { get; }

	/// <summary>A view of the component on <paramref name="entity"/>, which is not checked.</summary>
	static abstract TSelf FromEntity(Entity entity);

	/// <summary>The entity this component belongs to.</summary>
	Entity Entity { get; }
}

/// <summary>A reflected engine component type, looked up by its stable name.</summary>
public sealed class ComponentType
{
	private ComponentType(string name, uint typeId)
	{
		Name = name;
		TypeId = typeId;
	}

	/// <summary>The type's stable name, e.g. "RigidBody".</summary>
	public string Name { get; }

	internal uint TypeId { get; }

	internal static unsafe ComponentType Find(string name)
	{
		byte[] bytes = Utf8.Encode(name);
		uint typeId = 0;
		fixed (byte* data = bytes)
		{
			if (Native.Api.FindComponentType(data, bytes.Length, &typeId) != NativeStatus.Ok)
			{
				throw new InvalidOperationException($"The engine has no component type '{name}'");
			}
		}
		return new ComponentType(name, typeId);
	}

	internal unsafe int FindProperty(string name)
	{
		byte[] bytes = Utf8.Encode(name);
		fixed (byte* data = bytes)
		{
			int index = Native.Api.FindProperty(TypeId, data, bytes.Length);
			if (index < 0)
			{
				throw new InvalidOperationException($"The engine's {Name} component has no property '{name}'");
			}
			return index;
		}
	}

	/// <inheritdoc/>
	public override string ToString() => Name;
}

/// <summary>Property access used by the generated component bindings.</summary>
internal static unsafe class ComponentAccess
{
	public static T Get<T>(Entity entity, ComponentType type, int property) where T : unmanaged
	{
		T value = default;
		Check(Native.Api.GetProperty(entity.Handle, type.TypeId, property, &value, sizeof(T)), entity, type);
		return value;
	}

	public static void Set<T>(Entity entity, ComponentType type, int property, T value) where T : unmanaged
	{
		Check(Native.Api.SetProperty(entity.Handle, type.TypeId, property, &value, sizeof(T)), entity, type);
	}

	public static bool GetBool(Entity entity, ComponentType type, int property)
	{
		return Get<byte>(entity, type, property) != 0;
	}

	public static void SetBool(Entity entity, ComponentType type, int property, bool value)
	{
		Set(entity, type, property, value ? (byte)1 : (byte)0);
	}

	public static string GetString(Entity entity, ComponentType type, int property)
	{
		byte* data = null;
		int length = 0;
		Check(Native.Api.GetStringProperty(entity.Handle, type.TypeId, property, &data, &length), entity, type);
		return Utf8.Decode(data, length);
	}

	public static void SetString(Entity entity, ComponentType type, int property, string value)
	{
		ArgumentNullException.ThrowIfNull(value);
		byte[] bytes = Utf8.Encode(value);
		fixed (byte* data = bytes)
		{
			Check(Native.Api.SetStringProperty(entity.Handle, type.TypeId, property, data, bytes.Length), entity, type);
		}
	}

	public static Entity GetEntity(Entity entity, ComponentType type, int property)
	{
		return new Entity(Get<ulong>(entity, type, property));
	}

	public static void SetEntity(Entity entity, ComponentType type, int property, Entity value)
	{
		Set(entity, type, property, value.Handle);
	}

	public static Asset GetAsset(Entity entity, ComponentType type, int property, AssetType assetType)
	{
		return new Asset(assetType, Get<uint>(entity, type, property));
	}

	public static void SetAsset(Entity entity, ComponentType type, int property, AssetType assetType, Asset value)
	{
		if (value.IsValid && value.Type != assetType)
		{
			throw new ArgumentException($"{type.Name} needs a {assetType} asset, not a {value.Type} asset");
		}
		Set(entity, type, property, value.Id);
	}

	/// <summary>Turns a native status into the matching exception.</summary>
	public static void Check(int status, Entity entity, ComponentType type)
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
