#include "Core/SceneSerializer.h"

#include "Core/Components.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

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

/** What writing a value needs besides the value: document ids of the saved entities and the asset resolver. */
struct FWriteContext
{
	const std::unordered_map<FEntity, int64>& Ids;
	IAssetResolver* Assets = nullptr;
	/** Writes entity references in place of Ids when set. */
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
			if (Context.WriteEntity != nullptr)
			{
				return Entity.IsNull() ? FJson(nullptr) : (*Context.WriteEntity)(Entity);
			}
			const auto Target = Context.Ids.find(Entity);
			return Target != Context.Ids.end() ? FJson(Target->second) : FJson(nullptr);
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

/** Script fields as { "Name": { "Type": "Float", "Value": 1.5 }, ... }, assets with an "AssetType" too. */
FJson WriteScriptFields(const std::vector<FScriptField>& Fields, const FWriteContext& Context)
{
	FJson Json = FJson::object();
	for (const FScriptField& Field : Fields)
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
		Json[Field.Name] = std::move(FieldJson);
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
			return "the Id of an entity in the document, or null";
		case EPropertyType::Asset:
			return "an asset reference, an asset id, or null";
		case EPropertyType::Scripts:
			return "an array of scripts, each {\"Class\": ..., \"Fields\": {...}}";
	}
	return "a valid value";
}

/** What reading a value needs besides the JSON: the loaded entities by document id, assets, and the warnings. */
struct FReadContext
{
	const std::unordered_map<int64, size_t>& IndexById;
	const std::vector<FEntity>& Entities;
	IAssetResolver* Assets = nullptr;
	std::vector<std::string>& Warnings;
	/** Reads entity references in place of document ids when set. */
	const FSceneSerializer::FEntityReader* ReadEntity = nullptr;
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
			if (Context.ReadEntity != nullptr)
			{
				const std::optional<FEntity> Entity = (*Context.ReadEntity)(Json);
				if (!Entity)
				{
					return false;
				}
				*static_cast<FEntity*>(Address) = *Entity;
				return true;
			}
			if (!ReadInteger(Json, std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max(), Integer))
			{
				return false;
			}
			const auto Found = Context.IndexById.find(Integer);
			if (Found == Context.IndexById.end())
			{
				return false;
			}
			*static_cast<FEntity*>(Address) = Context.Entities[Found->second];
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
				if (Context.Assets == nullptr)
				{
					Context.Warnings.push_back(Where + ": no asset resolver to find \"" + Path + "\"");
				}
				else
				{
					Id = Context.Assets->ResolveAssetPath(AssetType, Path);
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
			FJson& Value = PropertiesJson[Property.Name];
			if (Property.Type == EPropertyType::Enum)
			{
				const int64 Raw = Property.GetEnumValue(Component);
				const FEnumEntry* Entry = Property.Enum->FindByValue(Raw);
				Value = Entry != nullptr ? FJson(Entry->Name) : FJson(Raw);
			}
			else if (Property.Type == EPropertyType::Scripts)
			{
				Value = WriteScripts(Property.GetRef<std::vector<FScriptEntry>>(Component), Context);
			}
			else
			{
				Value = WriteValue(
					Property.Type, Property.AssetType, Property.Access(const_cast<void*>(Component)), Context);
			}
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
				bValid =
					ReadScripts(Value, Property->GetRef<std::vector<FScriptEntry>>(Component), Context, PropertyWhere);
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

/** Entities to save in document order: parents before children, children in order. */
std::vector<FEntity> CollectPreOrder(const FScene& Scene, std::span<const FEntity> Roots)
{
	std::vector<FEntity> Ordered;
	std::unordered_set<FEntity> Visited;
	std::vector<FEntity> Stack;
	for (FEntity Root : Roots)
	{
		if (!Scene.GetRegistry().HasComponent<FHierarchyComponent>(Root) || Visited.contains(Root))
		{
			continue;
		}
		Stack.push_back(Root);
		while (!Stack.empty())
		{
			const FEntity Entity = Stack.back();
			Stack.pop_back();
			if (!Visited.insert(Entity).second)
			{
				continue;
			}
			Ordered.push_back(Entity);
			const std::vector<FEntity>& Children = Scene.GetChildren(Entity);
			for (auto Child = Children.rbegin(); Child != Children.rend(); ++Child)
			{
				Stack.push_back(*Child);
			}
		}
	}
	return Ordered;
}
} // namespace

FSceneSerializer::FSceneSerializer(const FTypeRegistry& InTypes, IAssetResolver* InAssets)
	: Types(InTypes), Assets(InAssets)
{
}

FJson FSceneSerializer::SaveScene(const FScene& Scene, std::vector<FEntity>* OutEntities) const
{
	std::vector<FEntity> Roots;
	Scene.GetRegistry().ForEach<FHierarchyComponent>(
		[&Roots](FEntity Entity, const FHierarchyComponent& Hierarchy)
		{
			if (Hierarchy.Parent.IsNull())
			{
				Roots.push_back(Entity);
			}
		});
	// Entity indices follow creation order, which keeps saved files stable from one save to the next.
	std::sort(Roots.begin(), Roots.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	return SaveEntities(Scene, Roots, OutEntities);
}

FJson FSceneSerializer::SaveEntities(const FScene& Scene,
									 std::span<const FEntity> Roots,
									 std::vector<FEntity>* OutEntities) const
{
	// A listed entity that is a descendant of another listed one is saved as part of that one's subtree.
	std::vector<FEntity> TopRoots;
	for (FEntity Root : Roots)
	{
		const bool bCovered =
			std::any_of(Roots.begin(),
						Roots.end(),
						[&Scene, Root](FEntity Other) { return Other != Root && Scene.IsAncestorOf(Other, Root); });
		if (!bCovered)
		{
			TopRoots.push_back(Root);
		}
	}

	const std::vector<FEntity> Ordered = CollectPreOrder(Scene, TopRoots);
	std::unordered_map<FEntity, int64> Ids;
	for (size_t Index = 0; Index < Ordered.size(); ++Index)
	{
		Ids.emplace(Ordered[Index], static_cast<int64>(Index));
	}
	const FWriteContext Context{Ids, Assets};

	const FRegistry& Registry = Scene.GetRegistry();
	FJson EntitiesJson = FJson::array();
	for (size_t Index = 0; Index < Ordered.size(); ++Index)
	{
		const FEntity Entity = Ordered[Index];
		FJson EntityJson = FJson::object();
		EntityJson["Id"] = static_cast<int64>(Index);
		const FNameComponent* Name = Registry.FindComponent<FNameComponent>(Entity);
		EntityJson["Name"] = Name != nullptr ? Name->Name : std::string();
		const auto ParentId = Ids.find(Scene.GetParent(Entity));
		if (ParentId != Ids.end())
		{
			EntityJson["Parent"] = ParentId->second;
		}

		FJson ComponentsJson = WriteComponents(Types, Registry, Entity, Context);
		EntityJson["Components"] = std::move(ComponentsJson);
		EntitiesJson.push_back(std::move(EntityJson));
	}

	FJson Document = FJson::object();
	Document["Format"] = FormatName;
	Document["Version"] = FormatVersion;
	Document["Entities"] = std::move(EntitiesJson);
	if (OutEntities != nullptr)
	{
		*OutEntities = Ordered;
	}
	return Document;
}

FSceneLoadResult FSceneSerializer::Load(FScene& Scene, const FJson& Document, FEntity Parent) const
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

	std::unordered_map<int64, size_t> IndexById;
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
		if (!ReadInteger(*Id, std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max(), IdValue))
		{
			return Fail(DescribeEntity(EntityJson, Index) + ": \"Id\" must be an integer");
		}
		if (!IndexById.emplace(IdValue, Index).second)
		{
			return Fail(DescribeEntity(EntityJson, Index) + ": Id " + std::to_string(IdValue) + " is used twice");
		}
	}
	if (!Parent.IsNull() && !Scene.GetRegistry().HasComponent<FHierarchyComponent>(Parent))
	{
		return Fail("the parent to load under is not a valid scene entity");
	}

	// ---- Create entities, then link the hierarchy, then fill in components ----

	Result.bSuccess = true;
	Result.Entities.reserve(EntitiesJson.size());
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		std::string Name = "Entity";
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
		Result.Entities.push_back(Scene.CreateEntity(std::move(Name)));
	}

	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		const FEntity Entity = Result.Entities[Index];
		const auto ParentIt = EntityJson.find("Parent");
		bool bHasParent = false;
		if (ParentIt != EntityJson.end() && !ParentIt->is_null())
		{
			int64 ParentId = 0;
			const bool bIsInteger =
				ReadInteger(*ParentIt, std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max(), ParentId);
			const auto Found = bIsInteger ? IndexById.find(ParentId) : IndexById.end();
			if (Found == IndexById.end())
			{
				Result.Warnings.push_back(DescribeEntity(EntityJson, Index) +
										  ": \"Parent\" is not the Id of an entity in the document");
			}
			else if (!Scene.SetParent(Entity, Result.Entities[Found->second]))
			{
				Result.Warnings.push_back(DescribeEntity(EntityJson, Index) +
										  ": \"Parent\" would create a cycle and was ignored");
			}
			else
			{
				bHasParent = true;
			}
		}
		if (!bHasParent)
		{
			Result.Roots.push_back(Entity);
		}
	}
	if (!Parent.IsNull())
	{
		for (FEntity Root : Result.Roots)
		{
			Scene.SetParent(Root, Parent);
		}
	}

	FReadContext Context{IndexById, Result.Entities, Assets, Result.Warnings};
	FRegistry& Registry = Scene.GetRegistry();
	for (size_t Index = 0; Index < EntitiesJson.size(); ++Index)
	{
		const FJson& EntityJson = EntitiesJson[Index];
		const auto ComponentsIt = EntityJson.find("Components");
		if (ComponentsIt == EntityJson.end())
		{
			continue;
		}
		const std::string Where = DescribeEntity(EntityJson, Index);
		if (!ComponentsIt->is_object())
		{
			Result.Warnings.push_back(Where + ": \"Components\" must be an object");
			continue;
		}

		ReadComponents(Types, Registry, Result.Entities[Index], *ComponentsIt, Context, Where);
	}
	return Result;
}

FJson SaveValue(const FDynamicValue& Value, IAssetResolver* Assets)
{
	const std::unordered_map<FEntity, int64> NoIds;
	EAssetType AssetType = EAssetType::Mesh;
	const void* Address = GetValueAddress(Value, AssetType);
	return WriteValue(GetDynamicValueType(Value), AssetType, Address, FWriteContext{NoIds, Assets});
}

std::string LoadValue(const FJson& Json, FDynamicValue& OutValue, IAssetResolver* Assets)
{
	const std::unordered_map<int64, size_t> NoIds;
	const std::vector<FEntity> NoEntities;
	std::vector<std::string> Warnings;
	FReadContext Context{NoIds, NoEntities, Assets, Warnings};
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
	const std::unordered_map<FEntity, int64> NoIds;
	FWriteContext Context{NoIds, Assets, &WriteEntity, bWithTransient};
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
	const std::unordered_map<int64, size_t> NoIds;
	const std::vector<FEntity> NoEntities;
	FReadContext Context{NoIds, NoEntities, Assets, Warnings, &ReadEntity};
	ReadComponents(Types, Scene.GetRegistry(), Entity, Components, Context, Where);
	return Warnings;
}

bool FSceneSerializer::SaveSceneToFile(const FScene& Scene, const std::filesystem::path& Path) const
{
	return SaveJsonFile(Path, SaveScene(Scene));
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
