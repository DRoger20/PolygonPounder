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

	/// <summary>
	/// The registered component type with this stable name, an engine type or one the game registered. Throws if
	/// there is none. Generated component classes look up their type this way.
	/// </summary>
	public static unsafe ComponentType Find(string name)
	{
		ArgumentNullException.ThrowIfNull(name);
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

	/// <summary>
	/// The index of the property with this reflected name, for <see cref="Bindings.ComponentAccess"/>. Throws if the
	/// type has no such property.
	/// </summary>
	public unsafe int FindProperty(string name)
	{
		ArgumentNullException.ThrowIfNull(name);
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
