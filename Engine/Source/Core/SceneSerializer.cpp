#include "Core/SceneSerializer.h"

#include "Core/Components.h"

#include <algorithm>
#include <cmath>
#include <limits>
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

const char* DescribeExpected(const FPropertyInfo& Property)
{
	switch (Property.Type)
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
	}
	return "a valid value";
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

FJson FSceneSerializer::SaveScene(const FScene& Scene) const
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
	return SaveEntities(Scene, Roots);
}

FJson FSceneSerializer::SaveEntities(const FScene& Scene, std::span<const FEntity> Roots) const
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
				if (Property.HasFlag(EPropertyFlags::Transient))
				{
					continue;
				}
				FJson& Value = PropertiesJson[Property.Name];
				switch (Property.Type)
				{
					case EPropertyType::Bool:
						Value = Property.GetRef<bool>(Component);
						break;
					case EPropertyType::Int32:
						Value = Property.GetRef<int32>(Component);
						break;
					case EPropertyType::UInt32:
						Value = Property.GetRef<uint32>(Component);
						break;
					case EPropertyType::Float:
						Value = FloatToJson(Property.GetRef<float>(Component));
						break;
					case EPropertyType::Vec2:
						Value = FloatsToJson(&Property.GetRef<glm::vec2>(Component).x, 2);
						break;
					case EPropertyType::Vec3:
						Value = FloatsToJson(&Property.GetRef<glm::vec3>(Component).x, 3);
						break;
					case EPropertyType::Vec4:
						Value = FloatsToJson(&Property.GetRef<glm::vec4>(Component).x, 4);
						break;
					case EPropertyType::Quat:
					{
						const glm::quat& Rotation = Property.GetRef<glm::quat>(Component);
						const float Components[4] = {Rotation.x, Rotation.y, Rotation.z, Rotation.w};
						Value = FloatsToJson(Components, 4);
						break;
					}
					case EPropertyType::String:
						Value = Property.GetRef<std::string>(Component);
						break;
					case EPropertyType::Enum:
					{
						const int64 Raw = Property.GetEnumValue(Component);
						const FEnumEntry* Entry = Property.Enum->FindByValue(Raw);
						Value = Entry != nullptr ? FJson(Entry->Name) : FJson(Raw);
						break;
					}
					case EPropertyType::Entity:
					{
						const auto Target = Ids.find(Property.GetRef<FEntity>(Component));
						Value = Target != Ids.end() ? FJson(Target->second) : FJson(nullptr);
						break;
					}
					case EPropertyType::Asset:
					{
						const uint32 Id = Property.GetRef<uint32>(Component);
						if (Id == InvalidAssetId)
						{
							Value = nullptr;
						}
						else if (Assets != nullptr)
						{
							const std::string Path = Assets->GetAssetPath(Property.AssetType, Id);
							Value = Path.empty() ? FJson(nullptr) : FJson(Path);
						}
						else
						{
							Value = Id;
						}
						break;
					}
				}
			}
			ComponentsJson[Type->Name] = std::move(PropertiesJson);
		}
		EntityJson["Components"] = std::move(ComponentsJson);
		EntitiesJson.push_back(std::move(EntityJson));
	}

	FJson Document = FJson::object();
	Document["Format"] = FormatName;
	Document["Version"] = FormatVersion;
	Document["Entities"] = std::move(EntitiesJson);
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
	const FJson& EntitiesJson = *EntitiesIt;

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

		for (const auto& [TypeName, PropertiesJson] : ComponentsIt->items())
		{
			const FComponentTypeInfo* Type = Types.FindComponentType(TypeName);
			if (Type == nullptr)
			{
				Result.Warnings.push_back(Where + ": unknown component \"" + TypeName + "\"");
				continue;
			}
			if (!PropertiesJson.is_object())
			{
				Result.Warnings.push_back(Where + ": component \"" + TypeName + "\" must be an object");
				continue;
			}
			void* Component = Type->FindOrAdd(Registry, Result.Entities[Index]);

			for (const auto& [PropertyName, Value] : PropertiesJson.items())
			{
				const std::string PropertyWhere = Where + ": " + TypeName + "." + PropertyName;
				const FPropertyInfo* Property = Type->FindProperty(PropertyName);
				if (Property == nullptr)
				{
					Result.Warnings.push_back(PropertyWhere + " is not a property");
					continue;
				}
				if (Property->HasFlag(EPropertyFlags::Transient))
				{
					Result.Warnings.push_back(PropertyWhere + " is runtime state and is not loaded");
					continue;
				}

				bool bValid = false;
				int64 Integer = 0;
				switch (Property->Type)
				{
					case EPropertyType::Bool:
						if (Value.is_boolean())
						{
							Property->GetRef<bool>(Component) = Value.get<bool>();
							bValid = true;
						}
						break;
					case EPropertyType::Int32:
						if (ReadInteger(
								Value, std::numeric_limits<int32>::min(), std::numeric_limits<int32>::max(), Integer))
						{
							Property->GetRef<int32>(Component) = static_cast<int32>(Integer);
							bValid = true;
						}
						break;
					case EPropertyType::UInt32:
						if (ReadInteger(Value, 0, std::numeric_limits<uint32>::max(), Integer))
						{
							Property->GetRef<uint32>(Component) = static_cast<uint32>(Integer);
							bValid = true;
						}
						break;
					case EPropertyType::Float:
						bValid = ReadFloat(Value, Property->GetRef<float>(Component));
						break;
					case EPropertyType::Vec2:
						bValid = ReadFloats(Value, &Property->GetRef<glm::vec2>(Component).x, 2);
						break;
					case EPropertyType::Vec3:
						bValid = ReadFloats(Value, &Property->GetRef<glm::vec3>(Component).x, 3);
						break;
					case EPropertyType::Vec4:
						bValid = ReadFloats(Value, &Property->GetRef<glm::vec4>(Component).x, 4);
						break;
					case EPropertyType::Quat:
					{
						float Xyzw[4] = {};
						if (ReadFloats(Value, Xyzw, 4))
						{
							const glm::quat Rotation(Xyzw[3], Xyzw[0], Xyzw[1], Xyzw[2]);
							const float Length = glm::length(Rotation);
							if (std::isfinite(Length) && Length > 1e-6f)
							{
								// Hand written rotations are rarely unit length. Saved ones already are, and are kept
								// bit for bit so a save and load round trip is exact.
								Property->GetRef<glm::quat>(Component) =
									std::abs(Length - 1.0f) > 1e-5f ? Rotation / Length : Rotation;
								bValid = true;
							}
						}
						break;
					}
					case EPropertyType::String:
						if (Value.is_string())
						{
							Property->GetRef<std::string>(Component) = Value.get<std::string>();
							bValid = true;
						}
						break;
					case EPropertyType::Enum:
					{
						const FEnumEntry* Entry = nullptr;
						if (Value.is_string())
						{
							Entry = Property->Enum->FindByName(Value.get_ref<const std::string&>());
						}
						else if (ReadInteger(Value,
											 std::numeric_limits<int64>::min(),
											 std::numeric_limits<int64>::max(),
											 Integer))
						{
							Entry = Property->Enum->FindByValue(Integer);
						}
						if (Entry != nullptr)
						{
							Property->SetEnumValue(Component, Entry->Value);
							bValid = true;
						}
						break;
					}
					case EPropertyType::Entity:
						if (Value.is_null())
						{
							Property->GetRef<FEntity>(Component) = NullEntity;
							bValid = true;
						}
						else if (ReadInteger(Value,
											 std::numeric_limits<int64>::min(),
											 std::numeric_limits<int64>::max(),
											 Integer))
						{
							const auto Found = IndexById.find(Integer);
							if (Found != IndexById.end())
							{
								Property->GetRef<FEntity>(Component) = Result.Entities[Found->second];
								bValid = true;
							}
						}
						break;
					case EPropertyType::Asset:
						if (Value.is_null())
						{
							Property->GetRef<uint32>(Component) = InvalidAssetId;
							bValid = true;
						}
						else if (Value.is_string())
						{
							const std::string& Path = Value.get_ref<const std::string&>();
							uint32 Id = InvalidAssetId;
							if (Assets == nullptr)
							{
								Result.Warnings.push_back(PropertyWhere + ": no asset resolver to find \"" + Path +
														  "\"");
							}
							else
							{
								Id = Assets->ResolveAssetPath(Property->AssetType, Path);
								if (Id == InvalidAssetId)
								{
									Result.Warnings.push_back(PropertyWhere + ": cannot find " +
															  LexToString(Property->AssetType) + " \"" + Path + "\"");
								}
							}
							Property->GetRef<uint32>(Component) = Id;
							// The value itself was well formed; any problem finding it was reported above.
							bValid = true;
						}
						else if (ReadInteger(Value, 0, std::numeric_limits<uint32>::max(), Integer))
						{
							Property->GetRef<uint32>(Component) = static_cast<uint32>(Integer);
							bValid = true;
						}
						break;
				}
				if (!bValid)
				{
					Result.Warnings.push_back(PropertyWhere + " must be " + DescribeExpected(*Property) +
											  "; kept its previous value");
				}
			}
		}
	}
	return Result;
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
