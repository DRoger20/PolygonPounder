#include "Core/SceneSerializer.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/PathUtf8.h"
#include "Core/PrefabLibrary.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
// ---- Writing values ----

FJson FloatToJson(float Value)
{
	// JSON has no NaN or infinity; null makes the loader keep the default instead.
	return std::isfinite(Value) ? FJson(Value) : FJson(nullptr);
}

FJson FloatsToJson(const float* Values, int32 Count)
{
	FJson Array = FJson::array();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Array.push_back(FloatToJson(Values[Index]));
	}
	return Array;
}

/** What writing a value needs besides the value. */
struct FWriteContext
{
	IAssetResolver* Assets = nullptr;
	/** Writes references to entities, which are null without it. */
	const FSceneSerializer::FEntityWriter* WriteEntity = nullptr;
	bool bWithTransient = false;
};

/** Writes the value of any type except Enum and Scripts stored at Address (asset ids for Asset). */
FJson WriteValue(EPropertyType Type, EAssetType AssetType, const void* Address, const FWriteContext& Context)
{
	switch (Type)
	{
		case EPropertyType::Bool:
			return *static_cast<const bool*>(Address);
		case EPropertyType::Int32:
			return *static_cast<const int32*>(Address);
		case EPropertyType::UInt32:
			return *static_cast<const uint32*>(Address);
		case EPropertyType::Float:
			return FloatToJson(*static_cast<const float*>(Address));
		case EPropertyType::Vec2:
			return FloatsToJson(&static_cast<const glm::vec2*>(Address)->x, 2);
		case EPropertyType::Vec3:
			return FloatsToJson(&static_cast<const glm::vec3*>(Address)->x, 3);
		case EPropertyType::Vec4:
			return FloatsToJson(&static_cast<const glm::vec4*>(Address)->x, 4);
		case EPropertyType::Quat:
		{
			const glm::quat& Rotation = *static_cast<const glm::quat*>(Address);
			const float Components[4] = {Rotation.x, Rotation.y, Rotation.z, Rotation.w};
			return FloatsToJson(Components, 4);
		}
		case EPropertyType::String:
			return *static_cast<const std::string*>(Address);
		case EPropertyType::Entity:
		{
			const FEntity Entity = *static_cast<const FEntity*>(Address);
			return Entity.IsNull() || Context.WriteEntity == nullptr ? FJson(nullptr) : (*Context.WriteEntity)(Entity);
		}
		case EPropertyType::Asset:
		{
			const uint32 Id = *static_cast<const uint32*>(Address);
			if (Id == InvalidAssetId)
			{
				return nullptr;
			}
			if (Context.Assets == nullptr)
			{
				return Id;
			}
			const std::string Path = Context.Assets->GetAssetPath(AssetType, Id);
			return Path.empty() ? FJson(nullptr) : FJson(Path);
		}
		case EPropertyType::Enum:
		case EPropertyType::Scripts:
			break;
	}
	return nullptr;
}

/** The address of the value a dynamic value holds, as WriteValue and ReadValue expect it, and its asset type. */
template <typename TValue>
auto GetValueAddress(TValue& Value, EAssetType& OutAssetType)
{
	using FAddress = std::conditional_t<std::is_const_v<TValue>, const void*, void*>;
	return std::visit(
		[&OutAssetType](auto& Stored) -> FAddress
		{
			if constexpr (std::is_same_v<std::decay_t<decltype(Stored)>, FAssetRef>)
			{
				OutAssetType = Stored.Type;
				return &Stored.Id;
			}
			else
			{
				return &Stored;
			}
		},
		Value);
}

/** A script's field as { "Type": "Float", "Value": 1.5 }, an asset with an "AssetType" too. */
FJson WriteScriptField(const FScriptField& Field, const FWriteContext& Context)
{
	const EPropertyType Type = GetDynamicValueType(Field.Value);
	EAssetType AssetType = EAssetType::Mesh;
	const void* Address = GetValueAddress(Field.Value, AssetType);
	FJson FieldJson = FJson::object();
	FieldJson["Type"] = LexToString(Type);
	if (Type == EPropertyType::Asset)
	{
		FieldJson["AssetType"] = LexToString(AssetType);
	}
	FieldJson["Value"] = WriteValue(Type, AssetType, Address, Context);
	return FieldJson;
}

/** Script fields as { "Name": { "Type": "Float", "Value": 1.5 }, ... }. */
FJson WriteScriptFields(const std::vector<FScriptField>& Fields, const FWriteContext& Context)
{
	FJson Json = FJson::object();
	for (const FScriptField& Field : Fields)
	{
		Json[Field.Name] = WriteScriptField(Field, Context);
	}
	return Json;
}

/** Scripts as [ { "Class": "Game.Player", "Fields": { ... } }, ... ], in order. */
FJson WriteScripts(const std::vector<FScriptEntry>& Scripts, const FWriteContext& Context)
{
	FJson Json = FJson::array();
	for (const FScriptEntry& Script : Scripts)
	{
		FJson ScriptJson = FJson::object();
		ScriptJson["Class"] = Script.ClassName;
		ScriptJson["Fields"] = WriteScriptFields(Script.Fields, Context);
		Json.push_back(std::move(ScriptJson));
	}
	return Json;
}

// ---- Reading values ----

constexpr int64 MinId = std::numeric_limits<int64>::min();
/** One less than the largest, so that there is a next one. */
constexpr int64 MaxId = std::numeric_limits<int64>::max() - 1;

bool ReadInteger(const FJson& Json, int64 Min, int64 Max, int64& OutValue)
{
	int64 Value = 0;
	if (Json.is_number_unsigned())
	{
		const uint64 Unsigned = Json.get<uint64>();
		if (Unsigned > static_cast<uint64>(std::numeric_limits<int64>::max()))
		{
			return false;
		}
		Value = static_cast<int64>(Unsigned);
	}
	else if (Json.is_number_integer())
	{
		Value = Json.get<int64>();
	}
	else if (Json.is_number_float())
	{
		// Tools sometimes write whole numbers as 3.0; accept them if they are exact.
		const double Float = static_cast<double>(Json.get<float>());
		if (!std::isfinite(Float) || std::floor(Float) != Float || Float < static_cast<double>(Min) ||
			Float > static_cast<double>(Max))
		{
			return false;
		}
		Value = static_cast<int64>(Float);
	}
	else
	{
		return false;
	}
	if (Value < Min || Value > Max)
	{
		return false;
	}
	OutValue = Value;
	return true;
}

bool ReadFloat(const FJson& Json, float& OutValue)
{
	if (!Json.is_number())
	{
		return false;
	}
	const float Value = Json.get<float>();
	if (!std::isfinite(Value))
	{
		return false;
	}
	OutValue = Value;
	return true;
}

bool ReadFloats(const FJson& Json, float* OutValues, int32 Count)
{
	if (!Json.is_array() || Json.size() != static_cast<size_t>(Count))
	{
		return false;
	}
	float Values[4] = {};
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!ReadFloat(Json[static_cast<size_t>(Index)], Values[Index]))
		{
			return false;
		}
	}
	std::copy(Values, Values + Count, OutValues);
	return true;
}

const char* DescribeExpected(EPropertyType Type)
{
	switch (Type)
	{
		case EPropertyType::Bool:
			return "true or false";
		case EPropertyType::Int32:
			return "a 32-bit integer";
		case EPropertyType::UInt32:
			return "a non-negative 32-bit integer";
		case EPropertyType::Float:
			return "a number";
		case EPropertyType::Vec2:
			return "an array of 2 numbers";
		case EPropertyType::Vec3:
			return "an array of 3 numbers";
		case EPropertyType::Vec4:
			return "an array of 4 numbers";
		case EPropertyType::Quat:
			return "a non-zero quaternion [x, y, z, w]";
		case EPropertyType::String:
			return "a string";
		case EPropertyType::Enum:
			return "the name of an entry";
		case EPropertyType::Entity:
			return "the Id of an entity in the document (\"5/1\" for a part of an instance of a prefab), or null";
		case EPropertyType::Asset:
			return "an asset reference, an asset id, or null";
		case EPropertyType::Scripts:
			return "an array of scripts, each {\"Class\": ..., \"Fields\": {...}}";
	}
	return "a valid value";
}

/** What reading a value needs besides the JSON. */
struct FReadContext
{
	IAssetResolver* Assets = nullptr;
	std::vector<std::string>& Warnings;
	/** Reads references to entities, of which there are none without it. */
	const FSceneSerializer::FEntityReader* ReadEntity = nullptr;
	/** Of a part of an instance of a prefab, whose lists of scripts can be given as changes. */
	bool bInstance = false;
	/** Finds assets by path without Assets: what was kept of an instance has paths also where others have raw ids. */
	IAssetResolver* PathAssets = nullptr;
};

/**
 * Reads a value of any type except Enum and Scripts into Address (an asset id for Asset). Returns false, leaving
 * the value alone, if Json does not hold such a value. A well formed asset reference that cannot be resolved still
 * counts as read: it becomes InvalidAssetId with a warning that starts with Where.
 */
bool ReadValue(EPropertyType Type,
			   EAssetType AssetType,
			   const FJson& Json,
			   void* Address,
			   FReadContext& Context,
			   const std::string& Where)
{
	int64 Integer = 0;
	switch (Type)
	{
		case EPropertyType::Bool:
			if (!Json.is_boolean())
			{
				return false;
			}
			*static_cast<bool*>(Address) = Json.get<bool>();
			return true;
		case EPropertyType::Int32:
			if (!ReadInteger(Json, std::numeric_limits<int32>::min(), std::numeric_limits<int32>::max(), Integer))
			{
				return false;
			}
			*static_cast<int32*>(Address) = static_cast<int32>(Integer);
			return true;
		case EPropertyType::UInt32:
			if (!ReadInteger(Json, 0, std::numeric_limits<uint32>::max(), Integer))
			{
				return false;
			}
			*static_cast<uint32*>(Address) = static_cast<uint32>(Integer);
			return true;
		case EPropertyType::Float:
			return ReadFloat(Json, *static_cast<float*>(Address));
		case EPropertyType::Vec2:
			return ReadFloats(Json, &static_cast<glm::vec2*>(Address)->x, 2);
		case EPropertyType::Vec3:
			return ReadFloats(Json, &static_cast<glm::vec3*>(Address)->x, 3);
		case EPropertyType::Vec4:
			return ReadFloats(Json, &static_cast<glm::vec4*>(Address)->x, 4);
		case EPropertyType::Quat:
		{
			float Xyzw[4] = {};
			if (!ReadFloats(Json, Xyzw, 4))
			{
				return false;
			}
			const glm::quat Rotation(Xyzw[3], Xyzw[0], Xyzw[1], Xyzw[2]);
			const float Length = glm::length(Rotation);
			if (!std::isfinite(Length) || Length <= 1e-6f)
			{
				return false;
			}
			// Hand written rotations are rarely unit length. Saved ones already are, and are kept bit for bit so a
			// save and load round trip is exact.
			*static_cast<glm::quat*>(Address) = std::abs(Length - 1.0f) > 1e-5f ? Rotation / Length : Rotation;
			return true;
		}
		case EPropertyType::String:
			if (!Json.is_string())
			{
				return false;
			}
			*static_cast<std::string*>(Address) = Json.get<std::string>();
			return true;
		case EPropertyType::Entity:
		{
			if (Json.is_null())
			{
				*static_cast<FEntity*>(Address) = NullEntity;
				return true;
			}
			const std::optional<FEntity> Entity =
				Context.ReadEntity != nullptr ? (*Context.ReadEntity)(Json) : std::nullopt;
			if (!Entity)
			{
				return false;
			}
			*static_cast<FEntity*>(Address) = *Entity;
			return true;
		}
		case EPropertyType::Asset:
			if (Json.is_null())
			{
				*static_cast<uint32*>(Address) = InvalidAssetId;
				return true;
			}
			if (Json.is_string())
			{
				const std::string& Path = Json.get_ref<const std::string&>();
				uint32 Id = InvalidAssetId;
				IAssetResolver* const Assets = Context.Assets != nullptr ? Context.Assets : Context.PathAssets;
				if (Assets == nullptr)
				{
					Context.Warnings.push_back(Where + ": no asset resolver to find \"" + Path + "\"");
				}
				else
				{
					Id = Assets->ResolveAssetPath(AssetType, Path);
					if (Id == InvalidAssetId)
					{
						Context.Warnings.push_back(Where + ": cannot find " + LexToString(AssetType) + " \"" + Path +
												   "\"");
					}
				}
				*static_cast<uint32*>(Address) = Id;
				// The value itself was well formed; any problem finding it was reported above.
				return true;
			}
			if (!ReadInteger(Json, 0, std::numeric_limits<uint32>::max(), Integer))
			{
				return false;
			}
			*static_cast<uint32*>(Address) = static_cast<uint32>(Integer);
			return true;
		case EPropertyType::Enum:
		case EPropertyType::Scripts:
			break;
	}
	return false;
}

/**
 * Reads script fields written by WriteScriptFields. Returns false if Json is not an object. A field that is malformed
 * is skipped with a warning naming it (Where + "." + name); the others are still read.
 */
bool ReadScriptFields(const FJson& Json,
					  std::vector<FScriptField>& OutFields,
					  FReadContext& Context,
					  const std::string& Where)
{
	if (!Json.is_object())
	{
		return false;
	}
	std::vector<FScriptField> Fields;
	for (const auto& [Name, FieldJson] : Json.items())
	{
		const std::string FieldWhere = Where + "." + Name;
		const auto Skip = [&Context, &FieldWhere](const std::string& Problem)
		{ Context.Warnings.push_back(FieldWhere + " " + Problem + "; the field was skipped"); };
		if (!FieldJson.is_object())
		{
			Skip("must be an object with \"Type\" and \"Value\"");
			continue;
		}

		EPropertyType Type = EPropertyType::Bool;
		const auto TypeIt = FieldJson.find("Type");
		std::optional<FDynamicValue> Value;
		if (TypeIt != FieldJson.end() && TypeIt->is_string() &&
			LexFromString(TypeIt->get_ref<const std::string&>(), Type))
		{
			Value = MakeDynamicValue(Type);
		}
		if (!Value)
		{
			Skip("needs a \"Type\": Bool, Int32, UInt32, Float, Vec2, Vec3, Vec4, Quat, String, Entity or Asset");
			continue;
		}
		EAssetType AssetType = EAssetType::Mesh;
		if (Type == EPropertyType::Asset)
		{
			const auto AssetTypeIt = FieldJson.find("AssetType");
			if (AssetTypeIt == FieldJson.end() || !AssetTypeIt->is_string() ||
				!LexFromString(AssetTypeIt->get_ref<const std::string&>(), AssetType))
			{
				Skip("needs an \"AssetType\": Mesh, Texture, Environment, Sound or Font");
				continue;
			}
			Value = MakeDynamicValue(Type, AssetType);
		}
		const auto ValueIt = FieldJson.find("Value");
		EAssetType StoredAssetType = AssetType;
		if (ValueIt == FieldJson.end() ||
			!ReadValue(Type, AssetType, *ValueIt, GetValueAddress(*Value, StoredAssetType), Context, FieldWhere))
		{
			Skip(std::string("needs a \"Value\" that is ") + DescribeExpected(Type));
			continue;
		}
		Fields.push_back({Name, std::move(*Value)});
	}
	OutFields = std::move(Fields);
	return true;
}

/**
 * Reads what an instance of a prefab changes in the fields of the scripts it has from there (WriteScriptChanges).
 * Returns false if Json is not an object.
 */
bool ReadScriptChanges(const FJson& Json,
					   std::vector<FScriptEntry>& Scripts,
					   FReadContext& Context,
					   const std::string& Where)
{
	if (!Json.is_object())
	{
		return false;
	}
	for (const auto& [Class, FieldsJson] : Json.items())
	{
		const std::string ClassWhere = Where + "." + Class;
		const auto Script =
			std::find_if(Scripts.begin(),
						 Scripts.end(),
						 [&Name = Class](const FScriptEntry& Entry) { return Entry.ClassName == Name; });
		if (Script == Scripts.end())
		{
			Context.Warnings.push_back(ClassWhere + " is not in the prefab; its changes were skipped");
			continue;
		}
		if (!FieldsJson.is_object())
		{
			Context.Warnings.push_back(ClassWhere + " must be an object with the changed fields");
			continue;
		}
		FJson Changed = FJson::object();
		for (const auto& [Name, FieldJson] : FieldsJson.items())
		{
			std::erase_if(Script->Fields, [&Field = Name](const FScriptField& Saved) { return Saved.Name == Field; });
			if (!FieldJson.is_null())
			{
				Changed[Name] = FieldJson;
			}
		}
		std::vector<FScriptField> Fields;
		ReadScriptFields(Changed, Fields, Context, ClassWhere);
		std::move(Fields.begin(), Fields.end(), std::back_inserter(Script->Fields));
	}
	return true;
}

/**
 * Reads scripts written by WriteScripts. Returns false if Json is not an array. A script without a "Class" string is
 * skipped with a warning naming it (Where + "[index]"); malformed fields are reported by ReadScriptFields.
 */
bool ReadScripts(const FJson& Json,
				 std::vector<FScriptEntry>& OutScripts,
				 FReadContext& Context,
				 const std::string& Where)
{
	if (!Json.is_array())
	{
		return false;
	}
	std::vector<FScriptEntry> Scripts;
	for (size_t Index = 0; Index < Json.size(); ++Index)
	{
		const FJson& ScriptJson = Json[Index];
		const std::string ScriptWhere = Where + "[" + std::to_string(Index) + "]";
		const auto Class = ScriptJson.is_object() ? ScriptJson.find("Class") : ScriptJson.end();
		if (!ScriptJson.is_object() || Class == ScriptJson.end() || !Class->is_string())
		{
			Context.Warnings.push_back(ScriptWhere +
									   " must be an object with a \"Class\" string; the script was skipped");
			continue;
		}
		FScriptEntry& Script = Scripts.emplace_back();
		Script.ClassName = Class->get<std::string>();
		const auto Fields = ScriptJson.find("Fields");
		if (Fields != ScriptJson.end() && !ReadScriptFields(*Fields, Script.Fields, Context, ScriptWhere + ".Fields"))
		{
			Context.Warnings.push_back(
				ScriptWhere + ".Fields must be an object mapping field names to {\"Type\": ..., \"Value\": ...}"
							  "; the script has no saved field values");
		}
	}
	OutScripts = std::move(Scripts);
	return true;
}

/**
 * Format version 1 stored one script per entity, "Script": { "Class": ..., "Fields": ... }. Version 2 stores a list,
 * "Script": { "Scripts": [ { "Class": ..., "Fields": ... } ] }. Returns the entities with their Script components
 * converted; anything else, including keys a version 1 Script did not have, is left for the loader to report.
 */
FJson MigrateScriptsFromVersion1(const FJson& EntitiesJson)
{
	FJson Migrated = EntitiesJson;
	for (FJson& EntityJson : Migrated)
	{
		const auto Components = EntityJson.is_object() ? EntityJson.find("Components") : EntityJson.end();
		if (Components == EntityJson.end() || !Components->is_object())
		{
			continue;
		}
		const auto Script = Components->find("Script");
		if (Script == Components->end() || !Script->is_object())
		{
			continue;
		}
		FJson Converted = FJson::object();
		FJson Entry = FJson::object();
		for (const auto& [Key, Value] : Script->items())
		{
			if (Key == "Class" || Key == "Fields")
			{
				Entry[Key] = Value;
			}
			else
			{
				Converted[Key] = Value;
			}
		}
		Converted["Scripts"] = Entry.empty() ? FJson::array() : FJson::array({std::move(Entry)});
		*Script = std::move(Converted);
	}
	return Migrated;
}

/** The value of any property of a component. */
FJson WriteProperty(const FPropertyInfo& Property, const void* Component, const FWriteContext& Context)
{
	if (Property.Type == EPropertyType::Enum)
	{
		const int64 Raw = Property.GetEnumValue(Component);
		const FEnumEntry* Entry = Property.Enum->FindByValue(Raw);
		return Entry != nullptr ? FJson(Entry->Name) : FJson(Raw);
	}
	if (Property.Type == EPropertyType::Scripts)
	{
		return WriteScripts(Property.GetRef<std::vector<FScriptEntry>>(Component), Context);
	}
	return WriteValue(Property.Type, Property.AssetType, Property.Access(const_cast<void*>(Component)), Context);
}

/** An entity's reflected components as a "Components" object: every property but transient ones. */
FJson WriteComponents(const FTypeRegistry& Types,
					  const FRegistry& Registry,
					  FEntity Entity,
					  const FWriteContext& Context)
{
	FJson ComponentsJson = FJson::object();
	for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
	{
		const void* Component = Type->Find(Registry, Entity);
		if (Component == nullptr)
		{
			continue;
		}
		FJson PropertiesJson = FJson::object();
		for (const FPropertyInfo& Property : Type->Properties)
		{
			if (Property.HasFlag(EPropertyFlags::Transient) && !Context.bWithTransient)
			{
				continue;
			}
			PropertiesJson[Property.Name] = WriteProperty(Property, Component, Context);
		}
		ComponentsJson[Type->Name] = std::move(PropertiesJson);
	}
	return ComponentsJson;
}

/**
 * Reads a "Components" object (an object of component objects; the caller checks) into an entity, adding the
 * components it lacks. Unknown components and properties and bad values become warnings that start with Where.
 */
void ReadComponents(const FTypeRegistry& Types,
					FRegistry& Registry,
					FEntity Entity,
					const FJson& ComponentsJson,
					FReadContext& Context,
					const std::string& Where)
{
	for (const auto& [TypeName, PropertiesJson] : ComponentsJson.items())
	{
		const FComponentTypeInfo* Type = Types.FindComponentType(TypeName);
		if (Type == nullptr)
		{
			Context.Warnings.push_back(Where + ": unknown component \"" + TypeName + "\"");
			continue;
		}
		if (!PropertiesJson.is_object())
		{
			Context.Warnings.push_back(Where + ": component \"" + TypeName + "\" must be an object");
			continue;
		}
		void* Component = Type->FindOrAdd(Registry, Entity);

		for (const auto& [PropertyName, Value] : PropertiesJson.items())
		{
			const std::string PropertyWhere = Where + ": " + TypeName + "." + PropertyName;
			const FPropertyInfo* Property = Type->FindProperty(PropertyName);
			if (Property == nullptr)
			{
				Context.Warnings.push_back(PropertyWhere + " is not a property");
				continue;
			}
			if (Property->HasFlag(EPropertyFlags::Transient))
			{
				Context.Warnings.push_back(PropertyWhere + " is runtime state and is not loaded");
				continue;
			}

			bool bValid = false;
			if (Property->Type == EPropertyType::Enum)
			{
				const FEnumEntry* Entry = nullptr;
				int64 Integer = 0;
				if (Value.is_string())
				{
					Entry = Property->Enum->FindByName(Value.get_ref<const std::string&>());
				}
				else if (ReadInteger(
							 Value, std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max(), Integer))
				{
					Entry = Property->Enum->FindByValue(Integer);
				}
				if (Entry != nullptr)
				{
					Property->SetEnumValue(Component, Entry->Value);
					bValid = true;
				}
			}
			else if (Property->Type == EPropertyType::Scripts)
			{
				std::vector<FScriptEntry>& Scripts = Property->GetRef<std::vector<FScriptEntry>>(Component);
				bValid = ReadScripts(Value, Scripts, Context, PropertyWhere) ||
						 (Context.bInstance && ReadScriptChanges(Value, Scripts, Context, PropertyWhere));
			}
			else
			{
				bValid = ReadValue(
					Property->Type, Property->AssetType, Value, Property->Access(Component), Context, PropertyWhere);
			}
			if (!bValid)
			{
				Context.Warnings.push_back(PropertyWhere + " must be " + DescribeExpected(Property->Type) +
										   "; kept its previous value");
			}
		}
	}
}

std::string DescribeEntity(const FJson& EntityJson, size_t Index)
{
	std::string Description = "Entity #" + std::to_string(Index);
	const auto Name = EntityJson.find("Name");
	if (Name != EntityJson.end() && Name->is_string())
	{
		Description += " '" + Name->get<std::string>() + "'";
	}
	return Description;
}
/**
 * What differs between the fields of two lists with the same scripts: { "Game.Health": { "Max": { ... } } }, null for a
 * field that only the prefab has a value of. Nothing if the lists themselves differ, or have a class twice.
 */
std::optional<FJson> WriteScriptChanges(const std::vector<FScriptEntry>& Scripts,
										const std::vector<FScriptEntry>& Base,
										const FWriteContext& Compared,
										const FWriteContext& BaseCompared,
										const FWriteContext& Context)
{
	if (Scripts.size() != Base.size())
	{
		return std::nullopt;
	}
	std::set<std::string> Classes;
	FJson Json = FJson::object();
	for (size_t Index = 0; Index < Scripts.size(); ++Index)
	{
		const FScriptEntry& Script = Scripts[Index];
		if (Script.ClassName != Base[Index].ClassName || !Classes.insert(Script.ClassName).second)
		{
			return std::nullopt;
		}
		const FJson Before = WriteScriptFields(Base[Index].Fields, BaseCompared);
		FJson Changed = FJson::object();
		for (const FScriptField& Field : Script.Fields)
		{
			const auto Found = Before.find(Field.Name);
			if (Found == Before.end() || *Found != WriteScriptField(Field, Compared))
			{
				Changed[Field.Name] = WriteScriptField(Field, Context);
			}
		}
		for (const FScriptField& Field : Base[Index].Fields)
		{
			if (std::none_of(Script.Fields.begin(),
							 Script.Fields.end(),
							 [&Field](const FScriptField& Other) { return Other.Name == Field.Name; }))
			{
				Changed[Field.Name] = nullptr;
			}
		}
		if (!Changed.empty())
		{
			Json[Script.ClassName] = std::move(Changed);
		}
	}
	return Json;
}

/** Writes entities as a document, with what is part of an instance of a prefab in the entry of the instance. */
class FDocumentWriter
{
public:
	FDocumentWriter(const FTypeRegistry& InTypes,
					IAssetResolver* InAssets,
					FPrefabLibrary* InPrefabs,
					const FScene& InScene,
					const FSaveOptions& InOptions)
		: Types(InTypes), Assets(InAssets), Prefabs(InPrefabs), Scene(InScene), Registry(InScene.GetRegistry()),
		  Options(InOptions)
	{
	}

	FJson Write(std::span<const FEntity> Roots, FSavedEntities* OutSaved)
	{
		const std::vector<FEntity> Ordered = Scene.GetSubtrees(Roots);
		Saved.insert(Ordered.begin(), Ordered.end());
		for (const FEntity Entity : Ordered)
		{
			FindInstance(Entity);
		}
		std::vector<FEntity> Entries;
		for (const FEntity Entity : Ordered)
		{
			const auto Part = PartOf.find(Entity);
			const bool bAdded = Scene.IsAncestorOf(Options.Reverted, Entity) &&
								(Part == PartOf.end() || Part->second.Instance != Options.Reverted);
			if (!bAdded && (Part == PartOf.end() || Part->second.Instance == Entity))
			{
				Entries.push_back(Entity);
			}
		}
		ChooseReferences(Entries);

		FJson EntitiesJson = FJson::array();
		FSavedEntities Written;
		for (const FEntity Entity : Entries)
		{
			EntitiesJson.push_back(WriteEntry(Entity));
			Add(Written, Entity);
			if (const auto Instance = Instances.find(Entity); Instance != Instances.end() && Instance->second.Baseline)
			{
				for (const std::string& Part : Instance->second.Baseline->Parts)
				{
					if (const auto Found = Instance->second.Parts.find(Part); Found != Instance->second.Parts.end())
					{
						Add(Written, Found->second);
					}
				}
			}
		}
		FJson Document = FJson::object();
		Document["Format"] = FSceneSerializer::FormatName;
		Document["Version"] = FSceneSerializer::FormatVersion;
		Document["Entities"] = std::move(EntitiesJson);
		if (OutSaved != nullptr)
		{
			Written.Entries = std::move(Entries);
			*OutSaved = std::move(Written);
		}
		return Document;
	}

	/** FSceneSerializer::GetPrefabChanges. */
	FJson GetChanges(FEntity Entity)
	{
		const FEntity Roots[] = {FindPrefabInstance(Scene, Entity)};
		const std::vector<FEntity> Ordered = Scene.GetSubtrees(Roots);
		Saved.insert(Ordered.begin(), Ordered.end());
		Saved.insert(Entity);
		for (const FEntity Part : Saved)
		{
			FindInstance(Part);
		}
		ChooseReferences({Roots[0]});
		const auto Part = PartOf.find(Entity);
		if (Part == PartOf.end() || Instances.at(Part->second.Instance).Baseline == nullptr)
		{
			return FJson::object();
		}
		const FSceneSerializer::FEntityWriter WriteEntity = [this](FEntity Target) { return GetReference(Target); };
		FJson Changes = WriteChanges(Entity,
									 Instances.at(Part->second.Instance),
									 Part->second.Part,
									 FWriteContext{Assets, &WriteEntity},
									 EPlace::Ignored);
		return Changes;
	}

private:
	/** What is written of where an instance stands, which is its own in any case. */
	enum class EPlace
	{
		/** With all other changes. */
		Written,
		/** And nothing else. */
		Only,
		Ignored
	};

	struct FInstance
	{
		std::string Prefab;
		/** Null for one whose prefab could not be read. */
		const FPrefabBaseline* Baseline = nullptr;
		const FJson* Kept = nullptr;
		std::unordered_map<std::string, FEntity> Parts;
	};

	struct FPart
	{
		FEntity Instance;
		std::string Part;
	};

	/** The link that says what the entity is in the document, or null for an entity of its own. */
	const FPrefabLink* FindLink(FEntity Entity) const
	{
		const FPrefabLinksComponent* const Links = Registry.FindComponent<FPrefabLinksComponent>(Entity);
		if (Links == nullptr || Prefabs == nullptr)
		{
			return nullptr;
		}
		const auto IsSaved = [this](const FPrefabLink& Link) { return Saved.contains(Link.Instance); };
		auto First = Links->Links.begin();
		if (First != Links->Links.end() && First->Instance == Options.PrefabOf)
		{
			++First;
		}
		const auto Found = std::find_if(First, Links->Links.end(), IsSaved);
		return Found != Links->Links.end() ? &*Found : nullptr;
	}

	/** Notes what instance an entity is a part of, and whether the instance is there. */
	void FindInstance(FEntity Entity)
	{
		const FPrefabLink* const Link = FindLink(Entity);
		if (Link == nullptr)
		{
			return;
		}
		const FEntity Root = Link->Instance;
		auto Instance = Instances.find(Root);
		if (Instance == Instances.end())
		{
			const FPrefabLink* const Own = FindLink(Root);
			if (Own == nullptr || Own->Instance != Root || Own->Prefab.empty())
			{
				return;
			}
			FInstance Made;
			Made.Prefab = Own->Prefab;
			const std::optional<FJson>& Kept = Registry.GetComponent<FPrefabLinksComponent>(Root).Kept;
			if (Kept)
			{
				Made.Kept = &*Kept;
			}
			else
			{
				Made.Baseline =
					Root == Options.Changed ? Options.ChangedBaseline : Prefabs->FindBaseline(Own->Prefab, Types);
				if (Made.Baseline == nullptr)
				{
					return;
				}
			}
			Instance = Instances.emplace(Root, std::move(Made)).first;
		}
		const bool bKnown = Root == Entity || (Instance->second.Baseline != nullptr &&
											   Instance->second.Baseline->EntityByPart.contains(Link->Part));
		if (bKnown && Instance->second.Parts.emplace(Link->Part, Entity).second)
		{
			PartOf.emplace(Entity, FPart{Root, Link->Part});
		}
	}

	void ChooseReferences(const std::vector<FEntity>& Entries)
	{
		std::unordered_set<int64> Used;
		std::unordered_map<FEntity, int64> Ids;
		for (const FEntity Entity : Entries)
		{
			const FDocumentIdComponent* const Own = Registry.FindComponent<FDocumentIdComponent>(Entity);
			const std::optional<int64> Id = Options.ChooseId ? Options.ChooseId(Entity)
											: Own != nullptr ? std::optional<int64>(Own->Id)
															 : std::nullopt;
			if (Id && Used.insert(*Id).second)
			{
				Ids.emplace(Entity, *Id);
			}
		}
		int64 Next = Options.ChooseId ? Options.NextId : Scene.GetNextDocumentId();
		for (const FEntity Entity : Entries)
		{
			if (!Ids.contains(Entity))
			{
				while (!Used.insert(Next).second)
				{
					++Next;
				}
				Ids.emplace(Entity, Next);
			}
			References.emplace(Entity, FJson(Ids.at(Entity)));
		}
		for (const auto& [Entity, Part] : PartOf)
		{
			if (const auto Id = Ids.find(Part.Instance); Entity != Part.Instance && Id != Ids.end())
			{
				References.emplace(Entity, FJson(std::to_string(Id->second) + "/" + Part.Part));
			}
		}
	}

	FJson GetReference(FEntity Entity) const
	{
		const auto Found = References.find(Entity);
		return Found != References.end() ? Found->second : FJson(nullptr);
	}

	void Add(FSavedEntities& Written, FEntity Entity) const
	{
		const FJson Reference = GetReference(Entity);
		Written.Entities.push_back(Entity);
		Written.References.push_back(Reference.is_string() ? Reference.get<std::string>()
														   : std::to_string(Reference.get<int64>()));
	}

	std::string GetName(const FRegistry& Of, FEntity Entity) const
	{
		const FNameComponent* const Name = Of.FindComponent<FNameComponent>(Entity);
		return Name != nullptr ? Name->Name : std::string();
	}

	FJson WriteEntry(FEntity Entity)
	{
		const FSceneSerializer::FEntityWriter WriteEntity = [this](FEntity Target) { return GetReference(Target); };
		const FWriteContext Context{Assets, &WriteEntity};
		FJson EntityJson = FJson::object();
		EntityJson["Id"] = GetReference(Entity);
		EntityJson["Name"] = GetName(Registry, Entity);
		if (const FJson Parent = GetReference(Scene.GetParent(Entity)); !Parent.is_null())
		{
			EntityJson["Parent"] = Parent;
		}
		const auto Instance = Instances.find(Entity);
		if (Instance == Instances.end())
		{
			EntityJson["Components"] = WriteComponents(Types, Registry, Entity, Context);
			return EntityJson;
		}
		EntityJson["Prefab"] = Instance->second.Prefab;
		if (Instance->second.Kept != nullptr)
		{
			const FJson& Kept = *Instance->second.Kept;
			for (const auto& [Key, Value] : Kept.items())
			{
				if (!EntityJson.contains(Key) && Key != "Parent")
				{
					EntityJson[Key] = Value;
				}
			}
			EntityJson["Components"]["Transform"] = WriteComponents(Types, Registry, Entity, Context)["Transform"];
			return EntityJson;
		}
		WriteInstance(Entity, Instance->second, Context, EntityJson);
		return EntityJson;
	}

	/** What an instance changes of its prefab. */
	void WriteInstance(FEntity Root, const FInstance& Instance, const FWriteContext& Context, FJson& EntityJson) const
	{
		const bool bReverted = Root == Options.Reverted;
		const FJson RootChanges =
			WriteChanges(Root, Instance, std::string(), Context, bReverted ? EPlace::Only : EPlace::Written);
		for (const auto& [Key, Value] : RootChanges.items())
		{
			EntityJson[Key] = Value;
		}
		if (bReverted)
		{
			return;
		}
		const FPrefabBaseline& Baseline = *Instance.Baseline;
		FJson PartsJson = FJson::object();
		FJson RemovedJson = FJson::array();
		for (size_t Index = 0; Index < Baseline.Entities.size(); ++Index)
		{
			const std::string& Part = Baseline.Parts[Index];
			const FEntity Above = Baseline.Scene.GetParent(Baseline.Entities[Index]);
			const std::string& PartAbove = Baseline.PartByEntity.at(Above);
			const auto Found = Instance.Parts.find(Part);
			if (Found == Instance.Parts.end())
			{
				// What is below it has gone with it, or is written with another parent.
				if (Instance.Parts.contains(PartAbove))
				{
					RemovedJson.push_back(Part);
				}
				continue;
			}
			FJson Changes = WriteChanges(Found->second, Instance, Part, Context, EPlace::Written);
			const std::string Name = GetName(Registry, Found->second);
			if (Name != GetName(Baseline.Scene.GetRegistry(), Baseline.Entities[Index]))
			{
				Changes["Name"] = Name;
			}
			const FEntity Parent = Scene.GetParent(Found->second);
			const auto ParentPart = PartOf.find(Parent);
			if (ParentPart == PartOf.end() || ParentPart->second.Instance != Root ||
				ParentPart->second.Part != PartAbove)
			{
				Changes["Parent"] = GetReference(Parent);
			}
			if (!Changes.empty())
			{
				PartsJson[Part] = std::move(Changes);
			}
		}
		if (!PartsJson.empty())
		{
			EntityJson["Parts"] = std::move(PartsJson);
		}
		if (!RemovedJson.empty())
		{
			EntityJson["RemovedParts"] = std::move(RemovedJson);
		}
	}

	/** "Components" and "RemovedComponents" of a part of an instance, if there are any; where the root stands always.
	 */
	FJson WriteChanges(FEntity Entity,
					   const FInstance& Instance,
					   const std::string& Part,
					   const FWriteContext& Context,
					   EPlace Place) const
	{
		const FPrefabBaseline& Baseline = *Instance.Baseline;
		const FRegistry& BaseRegistry = Baseline.Scene.GetRegistry();
		const FEntity Base = Baseline.EntityByPart.at(Part);
		const FEntity Root = Instance.Parts.at(std::string());
		// References to entities of the same instance are compared by what those are in the prefab.
		const FSceneSerializer::FEntityWriter WritePart = [this, Root](FEntity Target)
		{
			const auto Found = PartOf.find(Target);
			return Found != PartOf.end() && Found->second.Instance == Root ? FJson("part " + Found->second.Part)
																		   : GetReference(Target);
		};
		const FSceneSerializer::FEntityWriter WriteBasePart = [&Baseline](FEntity Target)
		{
			const auto Found = Baseline.PartByEntity.find(Target);
			return Found != Baseline.PartByEntity.end() ? FJson("part " + Found->second) : FJson(nullptr);
		};
		// Raw ids of assets, which are the same for the same one.
		const FWriteContext Compared{nullptr, &WritePart};
		const FWriteContext BaseCompared{nullptr, &WriteBasePart};

		FJson Components = FJson::object();
		FJson Removed = FJson::array();
		for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
		{
			const void* const Component = Type->Find(Registry, Entity);
			const void* const BaseComponent = Type->Find(BaseRegistry, Base);
			if (Component == nullptr)
			{
				if (BaseComponent != nullptr)
				{
					Removed.push_back(Type->Name);
				}
				continue;
			}
			const bool bPlace = Part.empty() && Type->Name == "Transform";
			FJson Properties = FJson::object();
			for (const FPropertyInfo& Property : Type->Properties)
			{
				if (Property.HasFlag(EPropertyFlags::Transient))
				{
					continue;
				}
				const bool bOwn = bPlace && Property.Name != "Scale";
				if (Place == (bOwn ? EPlace::Ignored : EPlace::Only))
				{
					continue;
				}
				if (!bOwn && BaseComponent != nullptr &&
					WriteProperty(Property, Component, Compared) ==
						WriteProperty(Property, BaseComponent, BaseCompared))
				{
					continue;
				}
				std::optional<FJson> Changes;
				if (Property.Type == EPropertyType::Scripts && BaseComponent != nullptr)
				{
					Changes = WriteScriptChanges(Property.GetRef<std::vector<FScriptEntry>>(Component),
												 Property.GetRef<std::vector<FScriptEntry>>(BaseComponent),
												 Compared,
												 BaseCompared,
												 Context);
				}
				Properties[Property.Name] = Changes ? std::move(*Changes) : WriteProperty(Property, Component, Context);
			}
			if (!Properties.empty() || (BaseComponent == nullptr && Place != EPlace::Only))
			{
				Components[Type->Name] = std::move(Properties);
			}
		}
		FJson Changes = FJson::object();
		if (!Components.empty())
		{
			Changes["Components"] = std::move(Components);
		}
		if (!Removed.empty() && Place != EPlace::Only)
		{
			Changes["RemovedComponents"] = std::move(Removed);
		}
		return Changes;
	}

	const FTypeRegistry& Types;
	IAssetResolver* Assets;
	FPrefabLibrary* Prefabs;
	const FScene& Scene;
	const FRegistry& Registry;
	const FSaveOptions& Options;
	std::unordered_set<FEntity> Saved;
	std::unordered_map<FEntity, FInstance> Instances;
	std::unordered_map<FEntity, FPart> PartOf;
	std::unordered_map<FEntity, FJson> References;
};

/** Makes loading a prefab fail, with nothing left of it, if it has not exactly one entity at its root. */
void RequireOneRoot(FScene& Scene, FSceneLoadResult& Result)
{
	if (!Result.bSuccess || Result.Roots.size() == 1)
	{
		return;
	}
	for (const FEntity Root : Result.Roots)
	{
		Scene.DestroyEntity(Root);
	}
	FSceneLoadResult Failed;
	Failed.Error = "a prefab has one entity at its root, and this has " + std::to_string(Result.Roots.size());
	Failed.Warnings = std::move(Result.Warnings);
	Result = std::move(Failed);
}
} // namespace

/** What the documents that one call loads have in common. */
struct FSceneSerializer::FLoading
{
	/** The prefabs whose documents are being loaded, each in the one before. */
	std::vector<std::string> Opened;
	/** Those whose warnings are already in the result: a scene has many instances of one. */
	std::set<std::string> Reported;
	/** The first of Opened has an instance of itself in it, however deep. */
	bool bContainsItself = false;
	/** The document is that of an instance, whose parts have no Ids in the scene. */
	bool bInstance = false;
};

FSceneSerializer::FSceneSerializer(const FTypeRegistry& InTypes, IAssetResolver* InAssets)
	: FSceneSerializer(InTypes, InAssets, InAssets != nullptr ? InAssets->GetPrefabs() : nullptr)
{
}

FSceneSerializer::FSceneSerializer(const FTypeRegistry& InTypes, IAssetResolver* InAssets, FPrefabLibrary* InPrefabs)
	: Types(InTypes), Assets(InAssets), Prefabs(InPrefabs)
{
}

FJson FSceneSerializer::SaveScene(const FScene& Scene, FSavedEntities* OutSaved) const
{
	return SaveEntities(Scene, Scene.GetRoots(), OutSaved);
}

FJson FSceneSerializer::SaveEntities(const FScene& Scene,
									 std::span<const FEntity> Roots,
									 FSavedEntities* OutSaved,
									 const FSaveOptions& Options) const
{
	// A listed entity that is a descendant of another listed one is saved as part of that one's subtree.
	return FDocumentWriter(Types, Assets, Prefabs, Scene, Options).Write(Scene.GetTopmost(Roots), OutSaved);
}

FJson FSceneSerializer::MakeInstanceDocument(std::string_view Reference)
{
	return FJson{{"Format", FormatName},
				 {"Version", FormatVersion},
				 {"Entities", FJson::array({FJson{{"Id", 0}, {"Prefab", std::string(Reference)}}})}};
}

FJson FSceneSerializer::GetPrefabChanges(const FScene& Scene, FEntity Entity) const
{
	const FSaveOptions Options;
	return FDocumentWriter(Types, Assets, Prefabs, Scene, Options).GetChanges(Entity);
}

void FSceneSerializer::SetNextId(FJson& Document, int64 NextId)
{
	int64 Largest = -1;
	for (const FJson& Entity : Document["Entities"])
	{
		Largest = std::max(Largest, Entity["Id"].get<int64>());
	}
	if (NextId > Largest + 1)
	{
		Document["NextId"] = NextId;
	}
}

FSceneLoadResult FSceneSerializer::Load(FScene& Scene, const FJson& Document, FEntity Parent) const
{
	FLoading Loading;
	return LoadDocument(Scene, Document, Parent, Loading);
}

FSceneLoadResult FSceneSerializer::LoadPrefab(FScene& Scene,
											  const FJson& Document,
											  std::string_view Reference,
											  bool& bOutContainsItself) const
{
	FLoading Loading;
	Loading.Opened.emplace_back(Reference);
	FSceneLoadResult Result = LoadDocument(Scene, Document, NullEntity, Loading);
	bOutContainsItself = Loading.bContainsItself;
	RequireOneRoot(Scene, Result);
	return Result;
}

bool FSceneSerializer::LoadInstance(FScene& Scene,
									const std::string& Reference,
									FLoading& Loading,
									FSceneLoadResult& OutResult,
									std::string& OutError) const
{
	if (Prefabs == nullptr)
	{
		OutError = "there is no project to find it in";
		return false;
	}
	if (std::find(Loading.Opened.begin(), Loading.Opened.end(), Reference) != Loading.Opened.end())
	{
		Loading.bContainsItself |= Loading.Opened.front() == Reference;
		OutError = "it is in itself";
		return false;
	}
	const FJson* const Document = Prefabs->FindDocument(Reference, OutError);
	if (Document == nullptr)
	{
		return false;
	}
	// Its assets are paths, also where those of the document that it is in are raw ids.
	const FSceneSerializer Serializer(Types, Assets != nullptr ? Assets : &Prefabs->GetAssets(), Prefabs);
	Loading.Opened.push_back(Reference);
	const bool bOuterInstance = std::exchange(Loading.bInstance, true);
	OutResult = Serializer.LoadDocument(Scene, *Document, NullEntity, Loading);
	Loading.bInstance = bOuterInstance;
	Loading.Opened.pop_back();
	RequireOneRoot(Scene, OutResult);
	if (!OutResult.bSuccess)
	{
		OutError = OutResult.Error;
		return false;
	}
	if (!Loading.Reported.insert(Reference).second)
	{
		OutResult.Warnings.clear();
	}
	for (std::string& Warning : OutResult.Warnings)
	{
		Warning.insert(0, "Prefab \"" + Reference + "\": ");
	}

	// Its own entity first, and the others as they are.
	const FEntity Root = OutResult.Roots.front();
	const auto Place = std::find(OutResult.Entities.begin(), OutResult.Entities.end(), Root);
	const auto Index = Place - OutResult.Entities.begin();
	std::rotate(OutResult.Entities.begin(), Place, Place + 1);
	std::rotate(
		OutResult.References.begin(), OutResult.References.begin() + Index, OutResult.References.begin() + Index + 1);
	FRegistry& Registry = Scene.GetRegistry();
	for (size_t Part = 0; Part < OutResult.Entities.size(); ++Part)
	{
		const FEntity Entity = OutResult.Entities[Part];
		FPrefabLinksComponent* const Found = Registry.FindComponent<FPrefabLinksComponent>(Entity);
		std::vector<FPrefabLink>& Links =
			Found != nullptr ? Found->Links : Registry.AddComponent<FPrefabLinksComponent>(Entity).Links;
		Links.insert(Links.begin(),
					 Entity == Root ? FPrefabLink{Root, {}, Reference}
									: FPrefabLink{Root, OutResult.References[Part], {}});
	}
	return true;
}

FSceneLoadResult
FSceneSerializer::LoadDocument(FScene& Scene, const FJson& Document, FEntity Parent, FLoading& Loading) const
{
	FSceneLoadResult Result;
	const auto Fail = [&Result](std::string Error)
	{
		Result.Error = std::move(Error);
		return std::move(Result);
	};

	// ---- Validate everything structural before creating a single entity ----

	if (!Document.is_object())
	{
		return Fail("the document is not a JSON object");
	}
	const auto Format = Document.find("Format");
	if (Format == Document.end() || !Format->is_string() || Format->get<std::string>() != FormatName)
	{
		return Fail(std::string("\"Format\" must be \"") + FormatName + "\"");
	}
	const auto Version = Document.find("Version");
	int64 VersionNumber = 0;
	if (Version == Document.end() || !ReadInteger(*Version, 1, std::numeric_limits<int32>::max(), VersionNumber))
	{
		return Fail("\"Version\" must be a positive integer");
	}
	if (VersionNumber > FormatVersion)
	{
		return Fail("the document has version " + std::to_string(VersionNumber) + " but this engine reads up to " +
					std::to_string(FormatVersion));
	}
	const auto EntitiesIt = Document.find("Entities");
	if (EntitiesIt == Document.end() || !EntitiesIt->is_array())
	{
		return Fail("\"Entities\" must be an array");
	}
	// Older documents are brought up to the current format first, so everything below reads only that.
	FJson MigratedEntities;
	if (VersionNumber < 2)
	{
		MigratedEntities = MigrateScriptsFromVersion1(*EntitiesIt);
	}
	const FJson& EntitiesJson = VersionNumber < 2 ? MigratedEntities : *EntitiesIt;

	std::unordered_set<int64> UsedIds;
	std::vector<std::optional<int64>> Ids(EntitiesJson.size());
	int64 NextId = 0;
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		if (!EntityJson.is_object())
		{
			return Fail("Entity #" + std::to_string(Index) + " is not an object");
		}
		const auto Id = EntityJson.find("Id");
		if (Id == EntityJson.end())
		{
			continue;
		}
		int64 IdValue = 0;
		if (!ReadInteger(*Id, MinId, MaxId, IdValue))
		{
			return Fail(DescribeEntity(EntityJson, Index) + ": \"Id\" must be an integer");
		}
		if (!UsedIds.insert(IdValue).second)
		{
			return Fail(DescribeEntity(EntityJson, Index) + ": Id " + std::to_string(IdValue) + " is used twice");
		}
		Ids[Index] = IdValue;
		NextId = std::max(NextId, IdValue + 1);
	}
	if (const auto Next = Document.find("NextId"); Next != Document.end())
	{
		int64 Value = 0;
		if (ReadInteger(*Next, 0, MaxId, Value))
		{
			NextId = std::max(NextId, Value);
		}
	}
	FRegistry& Registry = Scene.GetRegistry();
	if (!Parent.IsNull() && !Registry.HasComponent<FHierarchyComponent>(Parent))
	{
		return Fail("the parent to load under is not a valid scene entity");
	}

	// ---- Create entities, then link the hierarchy, then fill in components ----

	Result.bSuccess = true;
	const bool bKeepIds = Registry.Num() == 0 && !Loading.bInstance;
	std::vector<FEntity> Entries;
	std::vector<std::string> EntryReferences;
	// Entities by what the document calls them, and the instances whose prefab could not be made.
	std::unordered_map<std::string, FEntity> ByReference;
	std::unordered_set<std::string> Unmade;
	const auto AddEntity = [&](FEntity Entity, std::string Reference)
	{
		ByReference.emplace(Reference, Entity);
		Result.Entities.push_back(Entity);
		Result.References.push_back(std::move(Reference));
	};
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		const int64 Id = Ids[Index] ? *Ids[Index] : NextId++;
		const std::string Reference = std::to_string(Id);
		EntryReferences.push_back(Reference);
		std::optional<std::string> Name;
		const auto NameIt = EntityJson.find("Name");
		if (NameIt != EntityJson.end())
		{
			if (NameIt->is_string())
			{
				Name = NameIt->get<std::string>();
			}
			else
			{
				Result.Warnings.push_back(DescribeEntity(EntityJson, Index) + ": \"Name\" must be a string");
			}
		}

		FEntity Entity = NullEntity;
		const auto PrefabIt = EntityJson.find("Prefab");
		if (PrefabIt != EntityJson.end())
		{
			const std::optional<std::string> Prefab =
				PrefabIt->is_string() ? FAssetManager::NormalizeReference(PrefabIt->get_ref<const std::string&>())
									  : std::nullopt;
			FSceneLoadResult Instance;
			std::string Error = "it is not a path inside the project";
			const bool bMade = Prefab && LoadInstance(Scene, *Prefab, Loading, Instance, Error);
			Result.Warnings.insert(Result.Warnings.end(), Instance.Warnings.begin(), Instance.Warnings.end());
			if (bMade)
			{
				Entity = Instance.Entities.front();
				if (Name)
				{
					Registry.GetComponent<FNameComponent>(Entity).Name = *Name;
				}
				AddEntity(Entity, Reference);
				for (size_t Part = 1; Part < Instance.Entities.size(); ++Part)
				{
					AddEntity(Instance.Entities[Part], Reference + "/" + Instance.References[Part]);
				}
			}
			else
			{
				const std::string Path = Prefab ? *Prefab : PrefabIt->is_string() ? PrefabIt->get<std::string>() : "";
				Result.Warnings.push_back(DescribeEntity(EntityJson, Index) + ": cannot make an instance of \"" + Path +
										  "\": " + Error);
				Entity = Scene.CreateEntity(Name ? *Name : PathToUtf8(PathFromUtf8(Path).stem()));
				FPrefabLinksComponent& Links = Registry.AddComponent<FPrefabLinksComponent>(Entity);
				Links.Links.push_back({Entity, {}, Path});
				Links.Kept = EntityJson;
				Unmade.insert(Reference);
				AddEntity(Entity, Reference);
			}
		}
		else
		{
			Entity = Scene.CreateEntity(Name ? std::move(*Name) : std::string("Entity"));
			AddEntity(Entity, Reference);
		}
		Entries.push_back(Entity);
		if (bKeepIds)
		{
			Registry.AddComponent<FDocumentIdComponent>(Entity, FDocumentIdComponent{Id});
		}
	}
	if (bKeepIds)
	{
		Scene.SetNextDocumentId(std::max(Scene.GetNextDocumentId(), NextId));
	}

	const FEntityReader ReadEntity = [&ByReference](const FJson& Json) -> std::optional<FEntity>
	{
		int64 Id = 0;
		const auto Found = Json.is_string()						 ? ByReference.find(Json.get_ref<const std::string&>())
						   : ReadInteger(Json, MinId, MaxId, Id) ? ByReference.find(std::to_string(Id))
																 : ByReference.end();
		return Found != ByReference.end() ? std::optional<FEntity>(Found->second) : std::nullopt;
	};
	// Puts an entity below another of the document, or says why it is not. False if it has no parent in the end.
	const auto LinkToParent = [&](FEntity Entity, const FJson& ParentJson, const std::string& Where)
	{
		std::optional<FEntity> Above = ReadEntity(ParentJson);
		if (!Above && ParentJson.is_string())
		{
			// What was below a part of an instance that could not be made stays with the instance.
			const std::string& Reference = ParentJson.get_ref<const std::string&>();
			const std::string InstanceId = Reference.substr(0, Reference.find('/'));
			if (Unmade.contains(InstanceId))
			{
				Above = ByReference.at(InstanceId);
			}
		}
		if (!Above)
		{
			Result.Warnings.push_back(Where + ": \"Parent\" is not the Id of an entity in the document");
			return false;
		}
		if (!Scene.SetParent(Entity, *Above))
		{
			Result.Warnings.push_back(Where + ": \"Parent\" would create a cycle and was ignored");
			return false;
		}
		return true;
	};
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const auto ParentIt = EntitiesJson[Index].find("Parent");
		if (ParentIt == EntitiesJson[Index].end() || ParentIt->is_null() ||
			!LinkToParent(Entries[Index], *ParentIt, DescribeEntity(EntitiesJson[Index], Index)))
		{
			Result.Roots.push_back(Entries[Index]);
		}
	}

	// ---- What instances of prefabs change ----

	FReadContext Context{Assets, Result.Warnings, &ReadEntity};
	Context.PathAssets = Prefabs != nullptr ? &Prefabs->GetAssets() : nullptr;
	const auto RemoveComponents = [&](FEntity Entity, const FJson& Json, const std::string& Where)
	{
		const auto Names = Json.find("RemovedComponents");
		if (Names == Json.end())
		{
			return;
		}
		if (!Names->is_array())
		{
			Result.Warnings.push_back(Where + ": \"RemovedComponents\" must be an array of names");
			return;
		}
		for (const FJson& TypeName : *Names)
		{
			const FComponentTypeInfo* const Type =
				TypeName.is_string() ? Types.FindComponentType(TypeName.get_ref<const std::string&>()) : nullptr;
			if (Type == nullptr || Type->Name == "Transform")
			{
				Result.Warnings.push_back(Where + ": \"RemovedComponents\" has " + WriteJson(TypeName) +
										  ", which is no component that can be removed");
				continue;
			}
			Type->Remove(Registry, Entity);
		}
	};
	struct FChanges
	{
		FEntity Entity;
		const FJson* Json = nullptr;
		std::string Where;
	};
	std::vector<FChanges> PartChanges;
	std::vector<FEntity> RemovedParts;
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		if (!EntityJson.contains("Prefab") || Unmade.contains(EntryReferences[Index]))
		{
			continue;
		}
		const std::string Where = DescribeEntity(EntityJson, Index);
		const auto FindPart = [&](const std::string& Part) -> FEntity
		{
			const auto Found = ByReference.find(EntryReferences[Index] + "/" + Part);
			if (Found == ByReference.end())
			{
				Result.Warnings.push_back(Where + ": its prefab has no part \"" + Part + "\" any more");
				return NullEntity;
			}
			return Found->second;
		};
		if (const auto Parts = EntityJson.find("Parts"); Parts != EntityJson.end() && Parts->is_object())
		{
			for (const auto& [Part, Json] : Parts->items())
			{
				const FEntity Entity = FindPart(Part);
				if (Entity.IsNull() || !Json.is_object())
				{
					continue;
				}
				PartChanges.push_back({Entity, &Json, Where + ": part \"" + Part + "\""});
				if (const auto NameIt = Json.find("Name"); NameIt != Json.end() && NameIt->is_string())
				{
					Registry.GetComponent<FNameComponent>(Entity).Name = NameIt->get<std::string>();
				}
				if (const auto ParentIt = Json.find("Parent"); ParentIt != Json.end())
				{
					if (ParentIt->is_null())
					{
						Scene.SetParent(Entity, NullEntity);
						Result.Roots.push_back(Entity);
					}
					else
					{
						LinkToParent(Entity, *ParentIt, PartChanges.back().Where);
					}
				}
			}
		}
		else if (Parts != EntityJson.end())
		{
			Result.Warnings.push_back(Where + ": \"Parts\" must be an object with the changes of each part");
		}
		if (const auto Removed = EntityJson.find("RemovedParts"); Removed != EntityJson.end() && Removed->is_array())
		{
			for (const FJson& Part : *Removed)
			{
				RemovedParts.push_back(FindPart(Part.is_string() ? Part.get<std::string>() : WriteJson(Part)));
			}
		}
		else if (Removed != EntityJson.end())
		{
			Result.Warnings.push_back(Where + ": \"RemovedParts\" must be an array of parts");
		}
	}
	if (!RemovedParts.empty())
	{
		for (const FEntity Part : RemovedParts)
		{
			if (Registry.IsValid(Part))
			{
				Scene.DestroyEntity(Part);
			}
		}
		const auto IsGone = [&Registry](FEntity Entity) { return !Registry.IsValid(Entity); };
		std::erase_if(ByReference, [&IsGone](const auto& Entry) { return IsGone(Entry.second); });
		std::erase_if(PartChanges, [&IsGone](const FChanges& Part) { return IsGone(Part.Entity); });
		std::erase_if(Result.Roots, IsGone);
		size_t Kept = 0;
		for (size_t Index = 0; Index < Result.Entities.size(); ++Index)
		{
			if (!IsGone(Result.Entities[Index]))
			{
				Result.Entities[Kept] = Result.Entities[Index];
				std::swap(Result.References[Kept++], Result.References[Index]);
			}
		}
		Result.Entities.resize(Kept);
		Result.References.resize(Kept);
	}
	if (!Parent.IsNull())
	{
		for (FEntity Root : Result.Roots)
		{
			Scene.SetParent(Root, Parent);
		}
	}

	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		const FEntity Entity = Entries[Index];
		const bool bInstance = EntityJson.contains("Prefab");
		const auto ComponentsIt = EntityJson.find("Components");
		// One that was below a part that is gone is gone with it.
		if (!Registry.IsValid(Entity))
		{
			continue;
		}
		const std::string Where = DescribeEntity(EntityJson, Index);
		Context.bInstance = bInstance;
		if (bInstance)
		{
			RemoveComponents(Entity, EntityJson, Where);
		}
		if (ComponentsIt == EntityJson.end())
		{
			continue;
		}
		if (!ComponentsIt->is_object())
		{
			Result.Warnings.push_back(Where + ": \"Components\" must be an object");
			continue;
		}
		if (Unmade.contains(EntryReferences[Index]))
		{
			// The rest are changes of components that it does not have. They are kept (FPrefabLinksComponent::Kept).
			if (const auto Transform = ComponentsIt->find("Transform"); Transform != ComponentsIt->end())
			{
				ReadComponents(Types, Registry, Entity, FJson{{"Transform", *Transform}}, Context, Where);
			}
			continue;
		}
		ReadComponents(Types, Registry, Entity, *ComponentsIt, Context, Where);
	}
	Context.bInstance = true;
	for (const FChanges& Part : PartChanges)
	{
		RemoveComponents(Part.Entity, *Part.Json, Part.Where);
		if (const auto ComponentsIt = Part.Json->find("Components");
			ComponentsIt != Part.Json->end() && ComponentsIt->is_object())
		{
			ReadComponents(Types, Registry, Part.Entity, *ComponentsIt, Context, Part.Where);
		}
	}
	return Result;
}

FJson SaveValue(const FDynamicValue& Value, IAssetResolver* Assets)
{
	EAssetType AssetType = EAssetType::Mesh;
	const void* Address = GetValueAddress(Value, AssetType);
	return WriteValue(GetDynamicValueType(Value), AssetType, Address, FWriteContext{Assets});
}

std::string LoadValue(const FJson& Json, FDynamicValue& OutValue, IAssetResolver* Assets)
{
	std::vector<std::string> Warnings;
	FReadContext Context{Assets, Warnings};
	const EPropertyType Type = GetDynamicValueType(OutValue);
	FDynamicValue Value = OutValue;
	EAssetType AssetType = EAssetType::Mesh;
	void* Address = GetValueAddress(Value, AssetType);
	if (!ReadValue(Type, AssetType, Json, Address, Context, "the asset"))
	{
		return std::string("it must be ") + DescribeExpected(Type);
	}
	if (!Warnings.empty())
	{
		return Warnings.front();
	}
	OutValue = std::move(Value);
	return {};
}

FJson FSceneSerializer::SaveComponents(const FScene& Scene,
									   FEntity Entity,
									   const FEntityWriter& WriteEntity,
									   bool bWithTransient) const
{
	const FWriteContext Context{Assets, &WriteEntity, bWithTransient};
	return WriteComponents(Types, Scene.GetRegistry(), Entity, Context);
}

std::vector<std::string> FSceneSerializer::LoadComponents(FScene& Scene,
														  FEntity Entity,
														  const FJson& Components,
														  const FEntityReader& ReadEntity,
														  const std::string& Where) const
{
	std::vector<std::string> Warnings;
	if (!Scene.GetRegistry().IsValid(Entity))
	{
		Warnings.push_back(Where + ": not an entity of the scene");
		return Warnings;
	}
	if (!Components.is_object())
	{
		Warnings.push_back(Where + ": \"Components\" must be an object");
		return Warnings;
	}
	FReadContext Context{Assets, Warnings, &ReadEntity};
	ReadComponents(Types, Scene.GetRegistry(), Entity, Components, Context, Where);
	return Warnings;
}

bool FSceneSerializer::SaveSceneToFile(const FScene& Scene, const std::filesystem::path& Path) const
{
	FJson Document = SaveScene(Scene);
	SetNextId(Document, Scene.GetNextDocumentId());
	return SaveJsonFile(Path, Document);
}

FSceneLoadResult FSceneSerializer::LoadFromFile(FScene& Scene, const std::filesystem::path& Path, FEntity Parent) const
{
	std::string Error;
	const std::optional<FJson> Document = LoadJsonFile(Path, &Error);
	if (!Document)
	{
		FSceneLoadResult Result;
		Result.Error = Error;
		return Result;
	}
	return Load(Scene, *Document, Parent);
}
