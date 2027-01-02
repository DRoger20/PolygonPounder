#include "Core/Reflection.h"

#include <algorithm>

const char* LexToString(EPropertyType Type)
{
	switch (Type)
	{
		case EPropertyType::Bool:
			return "Bool";
		case EPropertyType::Int32:
			return "Int32";
		case EPropertyType::UInt32:
			return "UInt32";
		case EPropertyType::Float:
			return "Float";
		case EPropertyType::Vec2:
			return "Vec2";
		case EPropertyType::Vec3:
			return "Vec3";
		case EPropertyType::Vec4:
			return "Vec4";
		case EPropertyType::Quat:
			return "Quat";
		case EPropertyType::String:
			return "String";
		case EPropertyType::Enum:
			return "Enum";
		case EPropertyType::Entity:
			return "Entity";
		case EPropertyType::Asset:
			return "Asset";
		case EPropertyType::Scripts:
			return "Scripts";
	}
	return "Unknown";
}

const char* LexToString(EAssetType Type)
{
	switch (Type)
	{
		case EAssetType::Mesh:
			return "Mesh";
		case EAssetType::Texture:
			return "Texture";
		case EAssetType::Environment:
			return "Environment";
		case EAssetType::Sound:
			return "Sound";
		case EAssetType::Font:
			return "Font";
		case EAssetType::Skeleton:
			return "Skeleton";
		case EAssetType::Animation:
			return "Animation";
		case EAssetType::Landscape:
			return "Landscape";
		case EAssetType::Material:
			return "Material";
	}
	return "Unknown";
}

bool LexFromString(std::string_view Text, EPropertyType& OutType)
{
	for (uint8 Index = 0; Index <= static_cast<uint8>(EPropertyType::Scripts); ++Index)
	{
		const EPropertyType Type = static_cast<EPropertyType>(Index);
		if (Text == LexToString(Type))
		{
			OutType = Type;
			return true;
		}
	}
	return false;
}

bool LexFromString(std::string_view Text, EAssetType& OutType)
{
	for (size_t Index = 0; Index < NumAssetTypes; ++Index)
	{
		const EAssetType Type = static_cast<EAssetType>(Index);
		if (Text == LexToString(Type))
		{
			OutType = Type;
			return true;
		}
	}
	return false;
}

EPropertyType GetDynamicValueType(const FDynamicValue& Value)
{
	static_assert(std::variant_size_v<FDynamicValue> == 11, "Update the property types of dynamic values");
	static_assert(std::is_same_v<std::variant_alternative_t<10, FDynamicValue>, FAssetRef>);
	// The alternatives follow EPropertyType up to Entity; Enum has no alternative.
	const size_t Index = Value.index();
	if (Index <= static_cast<size_t>(EPropertyType::String))
	{
		return static_cast<EPropertyType>(Index);
	}
	return Index == 9 ? EPropertyType::Entity : EPropertyType::Asset;
}

std::optional<FDynamicValue> MakeDynamicValue(EPropertyType Type, EAssetType AssetType)
{
	switch (Type)
	{
		case EPropertyType::Bool:
			return FDynamicValue(false);
		case EPropertyType::Int32:
			return FDynamicValue(int32(0));
		case EPropertyType::UInt32:
			return FDynamicValue(uint32(0));
		case EPropertyType::Float:
			return FDynamicValue(0.0f);
		case EPropertyType::Vec2:
			return FDynamicValue(glm::vec2(0.0f));
		case EPropertyType::Vec3:
			return FDynamicValue(glm::vec3(0.0f));
		case EPropertyType::Vec4:
			return FDynamicValue(glm::vec4(0.0f));
		case EPropertyType::Quat:
			return FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
		case EPropertyType::String:
			return FDynamicValue(std::string());
		case EPropertyType::Entity:
			return FDynamicValue(NullEntity);
		case EPropertyType::Asset:
			return FDynamicValue(FAssetRef{AssetType, InvalidAssetId});
		case EPropertyType::Enum:
		case EPropertyType::Scripts:
			break;
	}
	return std::nullopt;
}

const FEnumEntry* FEnumInfo::FindByName(std::string_view EntryName) const
{
	const auto Found =
		std::find_if(Entries.begin(), Entries.end(), [EntryName](const FEnumEntry& E) { return E.Name == EntryName; });
	return Found != Entries.end() ? &*Found : nullptr;
}

const FEnumEntry* FEnumInfo::FindByValue(int64 Value) const
{
	const auto Found =
		std::find_if(Entries.begin(), Entries.end(), [Value](const FEnumEntry& E) { return E.Value == Value; });
	return Found != Entries.end() ? &*Found : nullptr;
}

int64 FPropertyInfo::GetEnumValue(const void* Component) const
{
	PP_CHECKF(Type == EPropertyType::Enum, "GetEnumValue called on a property that is not an enum");
	const void* Storage = Access(const_cast<void*>(Component));
	switch (EnumSize)
	{
		case 1:
		{
			uint8 Raw = 0;
			std::memcpy(&Raw, Storage, 1);
			return bEnumSigned ? static_cast<int64>(static_cast<int8>(Raw)) : static_cast<int64>(Raw);
		}
		case 2:
		{
			uint16 Raw = 0;
			std::memcpy(&Raw, Storage, 2);
			return bEnumSigned ? static_cast<int64>(static_cast<int16>(Raw)) : static_cast<int64>(Raw);
		}
		case 4:
		{
			uint32 Raw = 0;
			std::memcpy(&Raw, Storage, 4);
			return bEnumSigned ? static_cast<int64>(static_cast<int32>(Raw)) : static_cast<int64>(Raw);
		}
		case 8:
		{
			int64 Raw = 0;
			std::memcpy(&Raw, Storage, 8);
			return Raw;
		}
		default:
			PP_CHECKF(false, "Unsupported enum size");
	}
	return 0;
}

void FPropertyInfo::SetEnumValue(void* Component, int64 Value) const
{
	PP_CHECKF(Type == EPropertyType::Enum, "SetEnumValue called on a property that is not an enum");
	PP_CHECKF(Enum->FindByValue(Value) != nullptr, "Value is not an entry of the enum");
	void* Storage = Access(Component);
	switch (EnumSize)
	{
		case 1:
		{
			const uint8 Raw = static_cast<uint8>(Value);
			std::memcpy(Storage, &Raw, 1);
			break;
		}
		case 2:
		{
			const uint16 Raw = static_cast<uint16>(Value);
			std::memcpy(Storage, &Raw, 2);
			break;
		}
		case 4:
		{
			const uint32 Raw = static_cast<uint32>(Value);
			std::memcpy(Storage, &Raw, 4);
			break;
		}
		case 8:
			std::memcpy(Storage, &Value, 8);
			break;
		default:
			PP_CHECKF(false, "Unsupported enum size");
	}
}

const FPropertyInfo* FComponentTypeInfo::FindProperty(std::string_view PropertyName) const
{
	const auto Found = std::find_if(Properties.begin(),
									Properties.end(),
									[PropertyName](const FPropertyInfo& P) { return P.Name == PropertyName; });
	return Found != Properties.end() ? &*Found : nullptr;
}

const FEnumInfo* FTypeRegistry::FindEnum(std::string_view Name) const
{
	const auto Found = std::find_if(
		Enums.begin(), Enums.end(), [Name](const std::unique_ptr<FEnumInfo>& Info) { return Info->Name == Name; });
	return Found != Enums.end() ? Found->get() : nullptr;
}

const FComponentTypeInfo* FTypeRegistry::FindComponentType(std::string_view Name) const
{
	const auto Found =
		std::find_if(ComponentTypes.begin(),
					 ComponentTypes.end(),
					 [Name](const std::unique_ptr<FComponentTypeInfo>& Info) { return Info->Name == Name; });
	return Found != ComponentTypes.end() ? Found->get() : nullptr;
}

const FComponentTypeInfo* FTypeRegistry::FindComponentTypeById(uint32 ComponentTypeId) const
{
	return ComponentTypeId < ComponentTypesById.size() ? ComponentTypesById[ComponentTypeId] : nullptr;
}

const FEnumInfo& FTypeRegistry::AddEnum(uint32 TypeId, std::unique_ptr<FEnumInfo> Info)
{
	PP_CHECKF(!Info->Name.empty(), "Enum names cannot be empty");
	PP_CHECKF(FindEnum(Info->Name) == nullptr, "Duplicate enum name");
	PP_CHECKF(!Info->Entries.empty(), "Enums need at least one entry");
	Info->TypeId = TypeId;
	if (TypeId >= EnumsByTypeId.size())
	{
		EnumsByTypeId.resize(static_cast<size_t>(TypeId) + 1, nullptr);
	}
	EnumsByTypeId[TypeId] = Info.get();
	Enums.push_back(std::move(Info));
	return *Enums.back();
}

FComponentTypeInfo& FTypeRegistry::AddComponentType(std::unique_ptr<FComponentTypeInfo> Info)
{
	PP_CHECKF(!Info->Name.empty(), "Component type names cannot be empty");
	PP_CHECKF(FindComponentType(Info->Name) == nullptr, "Duplicate component type name");
	if (Info->ComponentTypeId >= ComponentTypesById.size())
	{
		ComponentTypesById.resize(static_cast<size_t>(Info->ComponentTypeId) + 1, nullptr);
	}
	ComponentTypesById[Info->ComponentTypeId] = Info.get();
	ComponentTypes.push_back(std::move(Info));
	return *ComponentTypes.back();
}
