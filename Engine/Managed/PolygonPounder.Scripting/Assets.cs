using System;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>Kinds of asset. The order matches the engine's EAssetType.</summary>
public enum AssetType
{
	/// <summary>A renderable mesh.</summary>
	Mesh,
	/// <summary>A colour texture.</summary>
	Texture,
	/// <summary>An image based lighting environment.</summary>
	Environment,
	/// <summary>A sound.</summary>
	Sound,
	/// <summary>A TrueType or OpenType font, for text.</summary>
	Font,
	/// <summary>The bones of a model, by its file: <c>Models/Hero.fbx</c>.</summary>
	Skeleton,
	/// <summary>An animation of a model file: <c>Models/Hero.fbx#Walk</c>, or <c>Models/Walk.fbx</c> for the first
	/// one in it.</summary>
	Animation,
	/// <summary>The ground of a Landscape component: <c>Landscapes/Island.landscape</c>.</summary>
	Landscape,
	/// <summary>What a mesh looks like: <c>Materials/Brick.material</c>.</summary>
	Material,
}

/// <summary>A loaded asset. <c>default(Asset)</c> is no asset.</summary>
public readonly struct Asset : IEquatable<Asset>
{
	/// <summary>The engine id plus one, so the default value means "no asset".</summary>
	private readonly uint m_IdPlusOne;

	internal Asset(AssetType type, uint id)
	{
		Type = type;
		m_IdPlusOne = unchecked(id + 1);
	}

	/// <summary>What kind of asset this is.</summary>
	public AssetType Type { get; }

	/// <summary>True if this refers to an asset.</summary>
	public bool IsValid => m_IdPlusOne != 0;

	internal uint Id => unchecked(m_IdPlusOne - 1);

	/// <summary>The project relative reference the asset was loaded from, or null if it has none.</summary>
	public unsafe string? Path
	{
		get
		{
			if (!IsValid)
			{
				return null;
			}
			byte* data = null;
			int length = 0;
			return Native.Api.GetAssetPath((int)Type, Id, &data, &length) == NativeStatus.Ok
				? Utf8.Decode(data, length)
				: null;
		}
	}

	/// <inheritdoc/>
	public bool Equals(Asset other) => Type == other.Type && m_IdPlusOne == other.m_IdPlusOne;

	/// <inheritdoc/>
	public override bool Equals(object? obj) => obj is Asset other && Equals(other);

	/// <inheritdoc/>
	public override int GetHashCode() => HashCode.Combine(Type, m_IdPlusOne);

	/// <summary>Compares type and id.</summary>
	public static bool operator ==(Asset left, Asset right) => left.Equals(right);

	/// <summary>Compares type and id.</summary>
	public static bool operator !=(Asset left, Asset right) => !left.Equals(right);

	/// <inheritdoc/>
	public override string ToString() => IsValid ? $"{Type} '{Path ?? Id.ToString()}'" : "No asset";
}

/// <summary>
/// Says which kind of asset an <see cref="Asset"/> script field holds, so the editor offers the right assets while
/// the field is still empty: <c>[AssetField(AssetType.Texture)] public Asset Icon;</c>. Without it an empty field
/// is described as a mesh.
/// </summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property)]
public sealed class AssetFieldAttribute : Attribute
{
	/// <summary>Marks an asset field as holding assets of the given type.</summary>
	public AssetFieldAttribute(AssetType type)
	{
		Type = type;
	}

	/// <summary>The kind of asset the field holds.</summary>
	public AssetType Type { get; }
}

/// <summary>Loads assets through the engine's asset manager.</summary>
public static class Assets
{
	/// <summary>
	/// The asset with this reference, loading it on first use: a project relative path such as "Textures/Wood.png",
	/// a mesh or texture inside a model file ("Models/Ship.fbx#Hull", "Models/Ship.fbx#Wood.png"), or a built-in name
	/// such as "builtin:Cube". Returns an invalid asset if it cannot be loaded (the reason is logged) or the game
	/// runs without an asset manager.
	/// </summary>
	public static unsafe Asset Load(AssetType type, string reference)
	{
		ArgumentNullException.ThrowIfNull(reference);
		byte[] bytes = Utf8.Encode(reference);
		fixed (byte* data = bytes)
		{
			return new Asset(type, Native.Api.LoadAsset((int)type, data, bytes.Length));
		}
	}
}
