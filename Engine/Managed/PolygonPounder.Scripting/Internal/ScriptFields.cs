using System;
using System.Collections.Generic;
using System.Numerics;
using System.Reflection;
using System.Runtime.CompilerServices;

namespace PolygonPounder.Internal;

/// <summary>
/// Types a script field can have. The values match the engine's EPropertyType (which also has Enum = 9 and
/// ScriptFields = 12, neither of which a field can be) and their names are the "Type" names of scene files.
/// </summary>
internal enum FieldType
{
	Bool = 0,
	Int32 = 1,
	UInt32 = 2,
	Float = 3,
	Vec2 = 4,
	Vec3 = 5,
	Vec4 = 6,
	Quat = 7,
	String = 8,
	Entity = 10,
	Asset = 11,
}

/// <summary>One script field: a public field or a public property with a public setter.</summary>
internal sealed class ScriptField
{
	private readonly FieldInfo? m_Field;
	private readonly PropertyInfo? m_Property;

	public ScriptField(MemberInfo member, FieldType type)
	{
		m_Field = member as FieldInfo;
		m_Property = member as PropertyInfo;
		Name = member.Name;
		Type = type;
		DeclaredAssetType = member.GetCustomAttribute<AssetFieldAttribute>()?.Type;
	}

	public string Name { get; }

	public FieldType Type { get; }

	/// <summary>The asset type an Asset field declares with [AssetField], if any.</summary>
	public AssetType? DeclaredAssetType { get; }

	public object? GetValue(object script) => m_Field != null ? m_Field.GetValue(script) : m_Property!.GetValue(script);

	public void SetValue(object script, object? value)
	{
		if (m_Field != null)
		{
			m_Field.SetValue(script, value);
		}
		else
		{
			m_Property!.SetValue(script, value);
		}
	}
}

/// <summary>
/// Finds the script fields of script classes and moves their values across the native boundary in the layout
/// FScriptManagedApi::SetScriptField describes.
/// </summary>
internal static unsafe class ScriptFields
{
	public const int Applied = 0;
	public const int Skipped = 1;
	public const int Malformed = -1;

	private static readonly Dictionary<Type, ScriptField[]> s_Cache = new();

	private static readonly Dictionary<Type, FieldType> s_Types = new()
	{
		[typeof(bool)] = FieldType.Bool,
		[typeof(int)] = FieldType.Int32,
		[typeof(uint)] = FieldType.UInt32,
		[typeof(float)] = FieldType.Float,
		[typeof(Vector2)] = FieldType.Vec2,
		[typeof(Vector3)] = FieldType.Vec3,
		[typeof(Vector4)] = FieldType.Vec4,
		[typeof(Quaternion)] = FieldType.Quat,
		[typeof(string)] = FieldType.String,
		[typeof(Entity)] = FieldType.Entity,
		[typeof(Asset)] = FieldType.Asset,
	};

	/// <summary>Forgets every script type, so unloaded script assemblies are not kept alive.</summary>
	public static void Clear() => s_Cache.Clear();

	/// <summary>
	/// The script fields of a script class: public instance fields that are not readonly, then public instance
	/// properties with a public getter and setter, each of a supported type, in declaration order with base classes
	/// first. Members of other types are not script fields.
	/// </summary>
	public static ScriptField[] Get(Type scriptType)
	{
		if (s_Cache.TryGetValue(scriptType, out ScriptField[]? cached))
		{
			return cached;
		}
		var hierarchy = new List<Type>();
		for (Type? type = scriptType; type != null && type != typeof(Script); type = type.BaseType)
		{
			hierarchy.Add(type);
		}
		hierarchy.Reverse();

		var fields = new List<ScriptField>();
		var names = new HashSet<string>(StringComparer.Ordinal);
		const BindingFlags Flags = BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly;
		foreach (Type type in hierarchy)
		{
			var members = new List<MemberInfo>();
			foreach (FieldInfo field in type.GetFields(Flags))
			{
				if (!field.IsInitOnly && !field.IsLiteral)
				{
					members.Add(field);
				}
			}
			foreach (PropertyInfo property in type.GetProperties(Flags))
			{
				if (property.GetIndexParameters().Length == 0 && property.GetMethod is { IsPublic: true } &&
					property.SetMethod is { IsPublic: true })
				{
					members.Add(property);
				}
			}
			// Metadata tokens follow declaration order within each kind; fields sort before properties.
			members.Sort((left, right) => left.MetadataToken.CompareTo(right.MetadataToken));
			foreach (MemberInfo member in members)
			{
				Type valueType = member is FieldInfo field ? field.FieldType : ((PropertyInfo)member).PropertyType;
				// An override of a base class property is the same field.
				if (s_Types.TryGetValue(valueType, out FieldType fieldType) && names.Add(member.Name))
				{
					fields.Add(new ScriptField(member, fieldType));
				}
			}
		}
		ScriptField[] result = fields.ToArray();
		s_Cache[scriptType] = result;
		return result;
	}

	/// <summary>Sets one field of a script from a value in the native layout, logging why if it cannot.</summary>
	public static int Apply(Script script, string name, int type, int assetType, void* value, int size)
	{
		if (!TryRead(type, assetType, value, size, out object? decoded))
		{
			return Malformed;
		}
		Type scriptType = script.GetType();
		ScriptField? field = Array.Find(Get(scriptType), candidate => candidate.Name == name);
		if (field == null)
		{
			Log.Warning($"Script '{scriptType.FullName}' on {script.Entity} has no script field '{name}'; its saved " +
						"value was ignored");
			return Skipped;
		}
		if ((int)field.Type != type)
		{
			Log.Warning($"Field '{name}' of script '{scriptType.FullName}' on {script.Entity} is {field.Type} but its " +
						$"saved value is {(FieldType)type}; the value was ignored");
			return Skipped;
		}
		field.SetValue(script, decoded);
		return Applied;
	}

	/// <summary>Reports every script field of an instance with its current value.</summary>
	public static void Describe(object script, void* context,
		delegate* unmanaged[Cdecl]<void*, byte*, int, int, int, void*, int, void> addField)
	{
		foreach (ScriptField field in Get(script.GetType()))
		{
			byte[] name = Utf8.Encode(field.Name);
			byte[] value = Encode(field, field.GetValue(script), out AssetType assetType);
			fixed (byte* namePointer = name)
			fixed (byte* valuePointer = value)
			{
				addField(context, namePointer, name.Length, (int)field.Type, (int)assetType, valuePointer, value.Length);
			}
		}
	}

	/// <summary>A field value in the native layout, plus the asset type of Asset values.</summary>
	private static byte[] Encode(ScriptField field, object? value, out AssetType assetType)
	{
		assetType = default;
		switch (field.Type)
		{
			case FieldType.Bool:
				return new[] { value is true ? (byte)1 : (byte)0 };
			case FieldType.Int32:
				return ToBytes((int)value!);
			case FieldType.UInt32:
				return ToBytes((uint)value!);
			case FieldType.Float:
				return ToBytes((float)value!);
			case FieldType.Vec2:
				return ToBytes((Vector2)value!);
			case FieldType.Vec3:
				return ToBytes((Vector3)value!);
			case FieldType.Vec4:
				return ToBytes((Vector4)value!);
			case FieldType.Quat:
				return ToBytes((Quaternion)value!);
			case FieldType.String:
				// Fields hold text, so a null string is reported as empty text.
				return Utf8.Encode((string?)value ?? string.Empty);
			case FieldType.Entity:
				return ToBytes(((Entity)value!).Handle);
			case FieldType.Asset:
				var asset = (Asset)value!;
				// An unset asset field has no type of its own; [AssetField] says which kind it holds.
				assetType = asset.IsValid ? asset.Type : field.DeclaredAssetType ?? asset.Type;
				return ToBytes(asset.Id);
			default:
				throw new InvalidOperationException($"Unsupported script field type {field.Type}");
		}
	}

	private static byte[] ToBytes<T>(T value) where T : unmanaged
	{
		var bytes = new byte[sizeof(T)];
		Unsafe.WriteUnaligned(ref bytes[0], value);
		return bytes;
	}

	private static bool TryRead(int type, int assetType, void* value, int size, out object? decoded)
	{
		decoded = null;
		if (size < 0 || (value == null && size > 0))
		{
			return false;
		}
		switch ((FieldType)type)
		{
			case FieldType.Bool:
				decoded = size == 1 ? (object)(*(byte*)value != 0) : null;
				break;
			case FieldType.Int32:
				decoded = ReadUnmanaged<int>(value, size);
				break;
			case FieldType.UInt32:
				decoded = ReadUnmanaged<uint>(value, size);
				break;
			case FieldType.Float:
				decoded = ReadUnmanaged<float>(value, size);
				break;
			case FieldType.Vec2:
				decoded = ReadUnmanaged<Vector2>(value, size);
				break;
			case FieldType.Vec3:
				decoded = ReadUnmanaged<Vector3>(value, size);
				break;
			case FieldType.Vec4:
				decoded = ReadUnmanaged<Vector4>(value, size);
				break;
			case FieldType.Quat:
				decoded = ReadUnmanaged<Quaternion>(value, size);
				break;
			case FieldType.String:
				decoded = Utf8.Decode((byte*)value, size);
				break;
			case FieldType.Entity:
				decoded = size == sizeof(ulong) ? (object)new Entity(*(ulong*)value) : null;
				break;
			case FieldType.Asset:
				bool knownType = assetType >= (int)AssetType.Mesh && assetType <= (int)AssetType.Sound;
				decoded = knownType && size == sizeof(uint)
					? (object)new Asset((AssetType)assetType, *(uint*)value)
					: null;
				break;
		}
		return decoded != null;
	}

	private static object? ReadUnmanaged<T>(void* value, int size) where T : unmanaged
	{
		return size == sizeof(T) ? Unsafe.ReadUnaligned<T>(value) : null;
	}
}
