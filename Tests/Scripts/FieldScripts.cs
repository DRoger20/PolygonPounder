using System;
using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// Has a script field of every type, plus members that are not script fields. OnStart reports what it received:
/// the entity name lists the scalar and text fields, the transform holds Tint, Aim and Rect, the Target entity is
/// renamed, and a MeshRenderer gets Model and Icon.
/// </summary>
public class FieldHolder : Script
{
	public bool Armed;
	public int Ammo = 5;
	public uint Mask = 7;
	public float Range = 1.5f;
	public Vector2 Size = new(1, 2);
	public Vector3 Tint = Vector3.One;
	public Vector4 Rect;
	public Quaternion Aim = Quaternion.Identity;
	public string Label = "Default";
	public Entity Target;
	[AssetField(AssetType.Texture)]
	public Asset Icon;
	public Asset Model;

	/// <summary>A property with a public setter is a script field too.</summary>
	public float Speed { get; set; } = 3;

#pragma warning disable CS0169, CS0414, CS0649 // Members that exist only to show they are not script fields.
	public readonly int ReadOnlyValue = 1;
	public const int Constant = 2;
	public static int Shared;
	private int m_Private;
	internal int InternalValue;
	public double Unsupported;
#pragma warning restore CS0169, CS0414, CS0649

	public int GetOnly => 4;

	public int PrivateSetter { get; private set; }

	public int this[int index]
	{
		get => index;
		set => _ = value;
	}

	protected override void OnStart()
	{
		Entity.Name = FormattableString.Invariant(
			$"{Armed}|{Ammo}|{Mask}|{Range}|{Size.X},{Size.Y}|{Label}|{Speed}|{Target.IsNull}");
		Transform.Position = Tint;
		Transform.Rotation = Aim;
		Transform.Scale = new Vector3(Rect.X, Rect.Y, Rect.Z);
		if (Target.IsValid)
		{
			Target.Name = "Targeted by " + Label;
		}
		MeshRenderer renderer = Entity.AddComponent<MeshRenderer>();
		renderer.Mesh = Model;
		renderer.Texture = Icon;
	}
}

/// <summary>Adds a field to FieldHolder's: described after all of the base class's.</summary>
public sealed class FieldHolderChild : FieldHolder
{
	public int Extra = 9;
}

/// <summary>Its Value setter throws for negative numbers.</summary>
public sealed class PickyFields : Script
{
	private int m_Value;

	public int Value
	{
		get => m_Value;
		set => m_Value = value >= 0 ? value : throw new ArgumentOutOfRangeException(nameof(value), "Must be positive");
	}

	protected override void OnStart() => Entity.Name = $"Value {Value}";
}

/// <summary>Counts its updates in a field and a property, for reading live field values.</summary>
public sealed class Ticker : Script
{
	public int Ticks;
	public string State { get; set; } = "Idle";

	protected override void OnUpdate(float deltaTime)
	{
		Ticks++;
		State = "Ticking";
	}
}
