using System;
using System.Buffers;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Numerics;
using System.Reflection;
using System.Text.Encodings.Web;
using System.Text.Json;

namespace PolygonPounder.Internal;

/// <summary>
/// Writes objects of the game's classes as saved games and reads them back, in the format of the engine's
/// FSaveGameStore. It looks at the classes anew each time and keeps nothing of them, as JsonSerializer would, which
/// would keep unloaded script assemblies alive.
/// </summary>
internal static class SaveData
{
	private const string FormatName = "PolygonPounderSave";
	private const int FormatVersion = 1;

	/// <summary>How deep objects may be inside each other: deeper ones are inside themselves.</summary>
	private const int MaxDepth = 48;

	/// <summary>A public field or property that is saved.</summary>
	private readonly record struct Member(string Name, Type Type, FieldInfo? Field, PropertyInfo? Property)
	{
		public object? GetValue(object target) => Field != null ? Field.GetValue(target) : Property!.GetValue(target);

		public void SetValue(object target, object? value)
		{
			if (Field != null)
			{
				Field.SetValue(target, value);
			}
			else
			{
				Property!.SetValue(target, value);
			}
		}
	}

	public static byte[] Write(object data)
	{
		var buffer = new ArrayBufferWriter<byte>();
		var options = new JsonWriterOptions
		{
			Indented = true,
			IndentCharacter = '\t',
			IndentSize = 1,
			// The file is no web page: names may stay readable in every language.
			Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
		};
		using (var writer = new Utf8JsonWriter(buffer, options))
		{
			writer.WriteStartObject();
			writer.WriteString("Format", FormatName);
			writer.WriteNumber("Version", FormatVersion);
			writer.WriteString("Class", data.GetType().FullName);
			writer.WritePropertyName("Values");
			WriteMembers(writer, data, data.GetType(), data.GetType().Name);
			writer.WriteEndObject();
		}
		return buffer.WrittenSpan.ToArray();
	}

	/// <summary>
	/// Sets the members of an object that a saved game has values for. False, after logging why, if the text is no
	/// saved game; <paramref name="what"/> names it.
	/// </summary>
	public static bool Read(byte[] text, object target, string what)
	{
		JsonDocument document;
		try
		{
			document = JsonDocument.Parse(text);
		}
		catch (JsonException exception)
		{
			Log.Error($"{what} cannot be read: {exception.Message}");
			return false;
		}
		using (document)
		{
			JsonElement root = document.RootElement;
			if (root.ValueKind != JsonValueKind.Object ||
				!root.TryGetProperty("Format", out JsonElement format) || format.ValueKind != JsonValueKind.String ||
				format.GetString() != FormatName || !root.TryGetProperty("Values", out JsonElement values) ||
				values.ValueKind != JsonValueKind.Object)
			{
				Log.Error($"{what} cannot be read: the file is no saved game");
				return false;
			}
			if (!root.TryGetProperty("Version", out JsonElement version) ||
				version.ValueKind != JsonValueKind.Number || !version.TryGetInt32(out int number) || number < 1 ||
				number > FormatVersion)
			{
				Log.Error($"{what} cannot be read: its version is not one this engine reads (up to {FormatVersion})");
				return false;
			}
			ReadMembers(values, target, target.GetType(), what, target.GetType().Name);
			return true;
		}
	}

	private static List<Member> GetMembers(Type type)
	{
		var members = new List<Member>();
		const BindingFlags Flags = BindingFlags.Public | BindingFlags.Instance;
		foreach (FieldInfo field in type.GetFields(Flags))
		{
			if (!field.IsInitOnly)
			{
				members.Add(new Member(field.Name, field.FieldType, field, null));
			}
		}
		foreach (PropertyInfo property in type.GetProperties(Flags))
		{
			if (property.GetIndexParameters().Length == 0 && property.GetMethod is { IsPublic: true } &&
				property.SetMethod is { IsPublic: true })
			{
				members.Add(new Member(property.Name, property.PropertyType, null, property));
			}
		}
		return members;
	}

	private static NotSupportedException CannotSave(string where, Type type, string? reason = null) =>
		new($"{where} cannot be saved: {reason ?? $"{type.Name} is no type that saved games can hold"}");

	/// <summary>The type of the elements if saved games hold the type as a list, else null.</summary>
	private static Type? GetElementType(Type type)
	{
		if (type.IsArray)
		{
			return type.GetArrayRank() == 1 ? type.GetElementType() : null;
		}
		return type.IsGenericType && type.GetGenericTypeDefinition() == typeof(List<>)
			? type.GetGenericArguments()[0]
			: null;
	}

	/// <summary>The type of the values if it is a dictionary with string keys, else null.</summary>
	private static Type? GetDictionaryValueType(Type type)
	{
		return type.IsGenericType && type.GetGenericTypeDefinition() == typeof(Dictionary<,>) &&
			   type.GetGenericArguments()[0] == typeof(string)
			? type.GetGenericArguments()[1]
			: null;
	}

	/// <summary>
	/// Whether a type is a class or struct of a game's, whose members are saved, and not one of the framework's or the
	/// engine's, whose members would mean nothing.
	/// </summary>
	private static bool HasMembers(Type type)
	{
		return !type.IsPrimitive && !type.IsAbstract && !type.IsPointer && !type.IsArray &&
			   !typeof(Delegate).IsAssignableFrom(type) && !typeof(Script).IsAssignableFrom(type) &&
			   !typeof(IEnumerable).IsAssignableFrom(type) && type.Assembly != typeof(object).Assembly &&
			   type.Assembly != typeof(Script).Assembly && type.Assembly != typeof(Vector3).Assembly;
	}

	// ---- Writing ----

	private static void WriteMembers(Utf8JsonWriter writer, object value, Type type, string where)
	{
		if (!HasMembers(type))
		{
			throw CannotSave(where, type);
		}
		writer.WriteStartObject();
		foreach (Member member in GetMembers(type))
		{
			writer.WritePropertyName(member.Name);
			WriteValue(writer, member.GetValue(value), member.Type, $"{where}.{member.Name}");
		}
		writer.WriteEndObject();
	}

	private static void WriteValue(Utf8JsonWriter writer, object? value, Type declaredType, string where)
	{
		if (writer.CurrentDepth > MaxDepth)
		{
			throw CannotSave(where, declaredType, "objects are inside each other without end");
		}
		Type type = Nullable.GetUnderlyingType(declaredType) ?? declaredType;
		if (type == typeof(Entity) || typeof(Script).IsAssignableFrom(type))
		{
			throw CannotSave(where, type, "entities and scripts are others the next time: save a name instead");
		}
		switch (value)
		{
			case null:
				writer.WriteNullValue();
				return;
			case Enum:
				writer.WriteStringValue(value.ToString());
				return;
			case string text:
				writer.WriteStringValue(text);
				return;
			case bool truth:
				writer.WriteBooleanValue(truth);
				return;
			case float number:
				WriteFloat(writer, number);
				return;
			case double number when double.IsFinite(number):
				writer.WriteNumberValue(number);
				return;
			case double:
				writer.WriteNullValue();
				return;
			case decimal number:
				writer.WriteNumberValue(number);
				return;
			case ulong number:
				writer.WriteNumberValue(number);
				return;
			case sbyte or byte or short or ushort or int or uint or long:
				writer.WriteNumberValue(Convert.ToInt64(value, CultureInfo.InvariantCulture));
				return;
			case Vector2 vector:
				WriteFloats(writer, vector.X, vector.Y);
				return;
			case Vector3 vector:
				WriteFloats(writer, vector.X, vector.Y, vector.Z);
				return;
			case Vector4 vector:
				WriteFloats(writer, vector.X, vector.Y, vector.Z, vector.W);
				return;
			case Quaternion rotation:
				WriteFloats(writer, rotation.X, rotation.Y, rotation.Z, rotation.W);
				return;
			case Asset asset:
				WriteAsset(writer, asset);
				return;
		}
		if (GetElementType(type) is { } elementType)
		{
			writer.WriteStartArray();
			int index = 0;
			foreach (object? element in (IEnumerable)value)
			{
				WriteValue(writer, element, elementType, $"{where}[{index++}]");
			}
			writer.WriteEndArray();
			return;
		}
		if (GetDictionaryValueType(type) is { } valueType)
		{
			writer.WriteStartObject();
			foreach (DictionaryEntry entry in (IDictionary)value)
			{
				writer.WritePropertyName((string)entry.Key);
				WriteValue(writer, entry.Value, valueType, $"{where}[\"{entry.Key}\"]");
			}
			writer.WriteEndObject();
			return;
		}
		if (value.GetType() != type)
		{
			throw CannotSave(where, type, $"it is a {type.Name} that holds a {value.GetType().Name}, and a file would " +
										  "not say which class to make again");
		}
		WriteMembers(writer, value, type, where);
	}

	private static void WriteFloat(Utf8JsonWriter writer, float value)
	{
		// JSON has no word for infinity and NaN; null leaves the member as its class makes it.
		if (float.IsFinite(value))
		{
			writer.WriteNumberValue(value);
		}
		else
		{
			writer.WriteNullValue();
		}
	}

	private static void WriteFloats(Utf8JsonWriter writer, params float[] values)
	{
		writer.WriteStartArray();
		foreach (float value in values)
		{
			WriteFloat(writer, value);
		}
		writer.WriteEndArray();
	}

	private static void WriteAsset(Utf8JsonWriter writer, Asset asset)
	{
		if (asset.Path is not { Length: > 0 } path)
		{
			writer.WriteNullValue();
			return;
		}
		writer.WriteStartObject();
		writer.WriteString("Type", asset.Type.ToString());
		writer.WriteString("Path", path);
		writer.WriteEndObject();
	}

	// ---- Reading ----

	private static void ReadMembers(JsonElement json, object target, Type type, string what, string where)
	{
		foreach (Member member in GetMembers(type))
		{
			if (!json.TryGetProperty(member.Name, out JsonElement value))
			{
				continue;
			}
			string memberWhere = $"{where}.{member.Name}";
			if (TryRead(value, member.Type, what, memberWhere, out object? read))
			{
				member.SetValue(target, read);
			}
			else if (value.ValueKind != JsonValueKind.Null)
			{
				Log.Warning($"{what} has a value for {memberWhere} that is no {member.Type.Name}: it is not used");
			}
		}
	}

	/// <summary>Reads a value of a type. False if the JSON holds none, such as null for a number.</summary>
	private static bool TryRead(JsonElement json, Type declaredType, string what, string where, out object? value)
	{
		value = null;
		Type? nullable = Nullable.GetUnderlyingType(declaredType);
		Type type = nullable ?? declaredType;
		if (type == typeof(Entity) || typeof(Script).IsAssignableFrom(type))
		{
			throw CannotSave(where, type, "entities and scripts are others the next time: save a name instead");
		}
		if (json.ValueKind == JsonValueKind.Null)
		{
			if (type == typeof(Asset) && nullable == null)
			{
				value = default(Asset);
				return true;
			}
			return nullable != null || !type.IsValueType;
		}
		if (type.IsEnum)
		{
			return json.ValueKind == JsonValueKind.String && Enum.TryParse(type, json.GetString(), out value);
		}
		if (type == typeof(string))
		{
			value = json.ValueKind == JsonValueKind.String ? json.GetString() : null;
			return value != null;
		}
		if (type == typeof(bool))
		{
			value = json.ValueKind is JsonValueKind.True or JsonValueKind.False ? json.GetBoolean() : null;
			return value != null;
		}
		if (type.IsPrimitive || type == typeof(decimal))
		{
			value = json.ValueKind == JsonValueKind.Number ? ReadNumber(json, type) : null;
			return value != null;
		}
		if (type == typeof(Vector2))
		{
			value = ReadFloats(json, 2) is { } v ? new Vector2(v[0], v[1]) : null;
			return value != null;
		}
		if (type == typeof(Vector3))
		{
			value = ReadFloats(json, 3) is { } v ? new Vector3(v[0], v[1], v[2]) : null;
			return value != null;
		}
		if (type == typeof(Vector4))
		{
			value = ReadFloats(json, 4) is { } v ? new Vector4(v[0], v[1], v[2], v[3]) : null;
			return value != null;
		}
		if (type == typeof(Quaternion))
		{
			value = ReadFloats(json, 4) is { } v ? new Quaternion(v[0], v[1], v[2], v[3]) : null;
			return value != null;
		}
		if (type == typeof(Asset))
		{
			value = ReadAsset(json);
			return value != null;
		}
		if (GetElementType(type) is { } elementType)
		{
			return TryReadList(json, type, elementType, what, where, out value);
		}
		if (GetDictionaryValueType(type) is { } valueType)
		{
			return TryReadDictionary(json, type, valueType, what, where, out value);
		}
		if (!HasMembers(type))
		{
			throw CannotSave(where, type);
		}
		if (json.ValueKind != JsonValueKind.Object)
		{
			return false;
		}
		if (!type.IsValueType && type.GetConstructor(Type.EmptyTypes) == null)
		{
			throw CannotSave(where, type, $"{type.Name} has no public constructor without parameters");
		}
		value = Activator.CreateInstance(type)!;
		ReadMembers(json, value, type, what, where);
		return true;
	}

	private static object? ReadNumber(JsonElement json, Type type)
	{
		switch (Type.GetTypeCode(type))
		{
			case TypeCode.SByte:
				return json.TryGetSByte(out sbyte int8) ? int8 : null;
			case TypeCode.Byte:
				return json.TryGetByte(out byte uint8) ? uint8 : null;
			case TypeCode.Int16:
				return json.TryGetInt16(out short int16) ? int16 : null;
			case TypeCode.UInt16:
				return json.TryGetUInt16(out ushort uint16) ? uint16 : null;
			case TypeCode.Int32:
				return json.TryGetInt32(out int int32) ? int32 : null;
			case TypeCode.UInt32:
				return json.TryGetUInt32(out uint uint32) ? uint32 : null;
			case TypeCode.Int64:
				return json.TryGetInt64(out long int64) ? int64 : null;
			case TypeCode.UInt64:
				return json.TryGetUInt64(out ulong uint64) ? uint64 : null;
			case TypeCode.Single:
				return json.TryGetSingle(out float single) && float.IsFinite(single) ? single : null;
			case TypeCode.Double:
				return json.TryGetDouble(out double number) && double.IsFinite(number) ? number : null;
			case TypeCode.Decimal:
				return json.TryGetDecimal(out decimal exact) ? exact : null;
			default:
				return null;
		}
	}

	private static float[]? ReadFloats(JsonElement json, int count)
	{
		if (json.ValueKind != JsonValueKind.Array || json.GetArrayLength() != count)
		{
			return null;
		}
		var values = new float[count];
		for (int index = 0; index < count; ++index)
		{
			JsonElement element = json[index];
			if (element.ValueKind != JsonValueKind.Number || !element.TryGetSingle(out values[index]) ||
				!float.IsFinite(values[index]))
			{
				return null;
			}
		}
		return values;
	}

	private static object? ReadAsset(JsonElement json)
	{
		if (json.ValueKind != JsonValueKind.Object || !json.TryGetProperty("Type", out JsonElement type) ||
			!json.TryGetProperty("Path", out JsonElement path) || type.ValueKind != JsonValueKind.String ||
			path.ValueKind != JsonValueKind.String || !Enum.TryParse(type.GetString(), out AssetType assetType))
		{
			return null;
		}
		// The engine logs why if it cannot be loaded.
		Asset asset = Assets.Load(assetType, path.GetString()!);
		return asset.IsValid ? asset : null;
	}

	private static bool TryReadList(
		JsonElement json, Type type, Type elementType, string what, string where, out object? value)
	{
		value = null;
		if (json.ValueKind != JsonValueKind.Array)
		{
			return false;
		}
		int count = json.GetArrayLength();
		IList list = type.IsArray ? Array.CreateInstance(elementType, count) : (IList)Activator.CreateInstance(type)!;
		for (int index = 0; index < count; ++index)
		{
			// One that does not fit fails the whole list: the others would move to other places in it.
			if (!TryRead(json[index], elementType, what, $"{where}[{index}]", out object? element))
			{
				return false;
			}
			if (type.IsArray)
			{
				list[index] = element;
			}
			else
			{
				list.Add(element);
			}
		}
		value = list;
		return true;
	}

	private static bool TryReadDictionary(
		JsonElement json, Type type, Type valueType, string what, string where, out object? value)
	{
		value = null;
		if (json.ValueKind != JsonValueKind.Object)
		{
			return false;
		}
		var dictionary = (IDictionary)Activator.CreateInstance(type)!;
		foreach (JsonProperty entry in json.EnumerateObject())
		{
			if (!TryRead(entry.Value, valueType, what, $"{where}[\"{entry.Name}\"]", out object? read))
			{
				return false;
			}
			dictionary[entry.Name] = read;
		}
		value = dictionary;
		return true;
	}
}
