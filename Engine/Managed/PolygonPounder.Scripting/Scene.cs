using System;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>The scene the running scripts belong to.</summary>
public static class Scene
{
	/// <summary>
	/// Plays another scene of the project from the next frame on, such as "Scenes/Level2.scene.json": every script of
	/// this one gets its OnDestroy, and the new scene starts as a game does. The rest of this frame runs as usual. What
	/// scenes share is kept in static members of the game's classes, but not entities or scripts, which go with their
	/// scene. Returns false, after the engine logs why, if there is no such scene. One that turns out to be unusable is
	/// reported when it is loaded, and this one plays on.
	/// </summary>
	public static unsafe bool Load(string path)
	{
		ArgumentNullException.ThrowIfNull(path);
		byte[] bytes = Utf8.Encode(path);
		fixed (byte* data = bytes)
		{
			return Native.Api.LoadScene(data, bytes.Length) == 1;
		}
	}

	/// <summary>Plays this scene from its start, as after the player lost; otherwise like <see cref="Load"/>.</summary>
	public static unsafe bool Restart() => Native.Api.RestartScene() == 1;

	/// <summary>
	/// The scene that plays, as <see cref="Load"/> takes it; empty for one that was never saved.
	/// </summary>
	public static unsafe string Path
	{
		get
		{
			byte* data = null;
			int length = 0;
			Native.Api.GetScenePath(&data, &length);
			return Utf8.Decode(data, length);
		}
	}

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
