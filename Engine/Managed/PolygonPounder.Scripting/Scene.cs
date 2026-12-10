using System;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>The scene the running scripts belong to.</summary>
public static class Scene
{
	/// <summary>Creates a root entity with a default transform.</summary>
	public static unsafe Entity CreateEntity(string name = "Entity")
	{
		ArgumentNullException.ThrowIfNull(name);
		byte[] bytes = Utf8.Encode(name);
		fixed (byte* data = bytes)
		{
			return new Entity(Native.Api.CreateEntity(data, bytes.Length));
		}
	}

	/// <summary>The first entity with this name, or <see cref="Entity.Null"/>.</summary>
	public static unsafe Entity FindEntity(string name)
	{
		ArgumentNullException.ThrowIfNull(name);
		byte[] bytes = Utf8.Encode(name);
		fixed (byte* data = bytes)
		{
			return new Entity(Native.Api.FindEntityByName(data, bytes.Length));
		}
	}

	/// <summary>
	/// Spawns a prefab: a scene document saved from a subtree, referenced by its project relative path (e.g.
	/// "Prefabs/Bullet.prefab.json"), or a model file ("Models/Ship.fbx", .fbx or .obj) as an entity per node with
	/// its meshes and materials. Its root is attached under <paramref name="parent"/> unless that is null.
	/// Returns the new root, or <see cref="Entity.Null"/> if the prefab could not be loaded (the reason is logged).
	/// </summary>
	public static unsafe Entity Instantiate(string prefab, Entity parent = default)
	{
		ArgumentNullException.ThrowIfNull(prefab);
		byte[] bytes = Utf8.Encode(prefab);
		fixed (byte* data = bytes)
		{
			return new Entity(Native.Api.Instantiate(data, bytes.Length, parent.Handle));
		}
	}
}
