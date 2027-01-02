#include "Gameplay/ValueType.h"

#include "Core/Assert.h"

#include <cstdio>
#include <limits>
#include <utility>

namespace
{
constexpr std::array<const char*, 12> KindNames = {
	"Exec", "Bool", "Int", "Float", "Vector2D", "Vector", "Rotator", "Color", "String", "Actor", "Class", "Asset"};
constexpr std::string_view ListSuffix = "[]";

/** As short as it can be: "0.5", "3". */
std::string FormatNumber(float Number)
{
	std::array<char, 48> Text{};
	std::snprintf(Text.data(), Text.size(), "%.6g", static_cast<double>(Number));
	return Text.data();
}

template <typename TVector>
std::string FormatNumbers(const TVector& Numbers)
{
	std::string Text;
	for (glm::length_t Index = 0; Index < TVector::length(); ++Index)
	{
		Text += (Index > 0 ? ", " : "") + FormatNumber(Numbers[Index]);
	}
	return Text;
}

int32 ToInt(float Number)
{
	// Numbers that an int cannot hold are undefined behaviour to convert.
	constexpr float Limit = 2147483648.0f;
	if (!(Number > -Limit))
	{
		return Number <= -Limit ? std::numeric_limits<int32>::min() : 0;
	}
	return Number < Limit ? static_cast<int32>(Number) : std::numeric_limits<int32>::max();
}

float ToFloat(const FDynamicValue& Value)
{
	if (const bool* const Flag = std::get_if<bool>(&Value))
	{
		return *Flag ? 1.0f : 0.0f;
	}
	if (const int32* const Whole = std::get_if<int32>(&Value))
	{
		return static_cast<float>(*Whole);
	}
	return std::get<float>(Value);
}

std::string ToText(const FDynamicValue& Value)
{
	switch (GetDynamicValueType(Value))
	{
		case EPropertyType::Bool:
			return std::get<bool>(Value) ? "true" : "false";
		case EPropertyType::Int32:
			return std::to_string(std::get<int32>(Value));
		case EPropertyType::Float:
			return FormatNumber(std::get<float>(Value));
		case EPropertyType::Vec2:
			return FormatNumbers(std::get<glm::vec2>(Value));
		case EPropertyType::Vec3:
			return FormatNumbers(std::get<glm::vec3>(Value));
		case EPropertyType::Vec4:
			return FormatNumbers(std::get<glm::vec4>(Value));
		default:
			return std::get<std::string>(Value);
	}
}

bool IsNumber(EValueKind Kind)
{
	return Kind == EValueKind::Bool || Kind == EValueKind::Int || Kind == EValueKind::Float;
}
} // namespace

std::string LexToString(const FValueType& Type)
{
	std::string Name =
		Type.Kind == EValueKind::Asset ? LexToString(Type.Asset) : KindNames[static_cast<size_t>(Type.Kind)];
	return Type.bList ? Name + std::string(ListSuffix) : Name;
}

const std::vector<FValueType>& GetValueTypes()
{
	static const std::vector<FValueType> Types = []
	{
		std::vector<FValueType> All;
		for (size_t Kind = static_cast<size_t>(EValueKind::Bool); Kind < static_cast<size_t>(EValueKind::Asset); ++Kind)
		{
			All.emplace_back(static_cast<EValueKind>(Kind));
		}
		for (size_t Asset = 0; Asset < NumAssetTypes; ++Asset)
		{
			All.emplace_back(static_cast<EAssetType>(Asset));
		}
		return All;
	}();
	return Types;
}

std::optional<FValueType> FindValueType(std::string_view Name)
{
	const bool bList = Name.ends_with(ListSuffix);
	if (bList)
	{
		Name.remove_suffix(ListSuffix.size());
	}
	for (FValueType Type : GetValueTypes())
	{
		if (LexToString(Type) == Name)
		{
			Type.bList = bList;
			return Type;
		}
	}
	return std::nullopt;
}

std::optional<FValueType> GetValueType(const FPropertyInfo& Property)
{
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			return EValueKind::Bool;
		case EPropertyType::Int32:
		case EPropertyType::UInt32:
			return EValueKind::Int;
		case EPropertyType::Float:
			return EValueKind::Float;
		case EPropertyType::Vec2:
			return EValueKind::Vector2D;
		case EPropertyType::Vec3:
			return Property.HasFlag(EPropertyFlags::Color) ? EValueKind::Color : EValueKind::Vector;
		case EPropertyType::Vec4:
			return EValueKind::Color;
		case EPropertyType::Quat:
			return EValueKind::Rotator;
		case EPropertyType::String:
		case EPropertyType::Enum:
			return EValueKind::String;
		case EPropertyType::Entity:
			return EValueKind::Actor;
		case EPropertyType::Asset:
			return Property.AssetType;
		default:
			return std::nullopt;
	}
}

FDynamicValue MakeDefaultValue(const FValueType& Type)
{
	switch (Type.Kind)
	{
		case EValueKind::Int:
			return int32{0};
		case EValueKind::Float:
			return 0.0f;
		case EValueKind::Vector2D:
			return FVector2D(0.0f);
		case EValueKind::Vector:
		case EValueKind::Rotator:
			return FVector(0.0f);
		case EValueKind::Color:
			return FVector4(1.0f);
		case EValueKind::String:
		case EValueKind::Class:
			return std::string();
		case EValueKind::Actor:
			return NullEntity;
		case EValueKind::Asset:
			return FAssetRef{Type.Asset, InvalidAssetId};
		default:
			return false;
	}
}

bool CanConvertValue(const FValueType& From, const FValueType& To)
{
	if (From == To)
	{
		return true;
	}
	if (From.bList || To.bList || From.Kind == EValueKind::Exec || To.Kind == EValueKind::Exec ||
		From.Kind == EValueKind::Asset)
	{
		return false;
	}
	switch (To.Kind)
	{
		case EValueKind::String:
			return true;
		case EValueKind::Int:
		case EValueKind::Float:
			return IsNumber(From.Kind);
		case EValueKind::Vector:
			return From.Kind == EValueKind::Color || From.Kind == EValueKind::Float || From.Kind == EValueKind::Int;
		case EValueKind::Color:
			return From.Kind == EValueKind::Vector;
		case EValueKind::Class:
			return From.Kind == EValueKind::String;
		default:
			return false;
	}
}

FDynamicValue ConvertValue(const FDynamicValue& Value, const FValueType& From, const FValueType& To)
{
	if (From == To)
	{
		return Value;
	}
	PP_CHECKF(CanConvertValue(From, To) && From.Kind != EValueKind::Actor, "A value of this type is no other");
	switch (To.Kind)
	{
		case EValueKind::Int:
			return ToInt(ToFloat(Value));
		case EValueKind::Float:
			return ToFloat(Value);
		case EValueKind::Vector:
			return From.Kind == EValueKind::Color ? FVector(std::get<FVector4>(Value)) : FVector(ToFloat(Value));
		case EValueKind::Color:
			return FVector4(std::get<FVector>(Value), 1.0f);
		default:
			return ToText(Value);
	}
}

FDynamicValue ToTypedValue(FDynamicValue Value)
{
	if (const uint32* const Whole = std::get_if<uint32>(&Value))
	{
		return static_cast<int32>(*Whole);
	}
	if (const FQuat* const Rotation = std::get_if<FQuat>(&Value))
	{
		const FRotator Angles(*Rotation);
		return FVector(Angles.Pitch, Angles.Yaw, Angles.Roll);
	}
	return Value;
}

FDynamicValue ToMemberValue(FDynamicValue Value, const FDynamicValue& Like)
{
	if (std::holds_alternative<uint32>(Like) && std::holds_alternative<int32>(Value))
	{
		return static_cast<uint32>(std::get<int32>(Value));
	}
	if (std::holds_alternative<FQuat>(Like) && std::holds_alternative<FVector>(Value))
	{
		const FVector& Angles = std::get<FVector>(Value);
		return FRotator(Angles.x, Angles.y, Angles.z).Quaternion();
	}
	return Value;
}

FDynamicValue GetTypedPropertyValue(const FPropertyInfo& Property, const void* Component)
{
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			return Property.GetRef<bool>(Component);
		case EPropertyType::Int32:
			return Property.GetRef<int32>(Component);
		case EPropertyType::UInt32:
			return static_cast<int32>(Property.GetRef<uint32>(Component));
		case EPropertyType::Float:
			return Property.GetRef<float>(Component);
		case EPropertyType::Vec2:
			return Property.GetRef<glm::vec2>(Component);
		case EPropertyType::Vec3:
		{
			const glm::vec3& Numbers = Property.GetRef<glm::vec3>(Component);
			if (Property.HasFlag(EPropertyFlags::Color))
			{
				return glm::vec4(Numbers, 1.0f);
			}
			return Numbers;
		}
		case EPropertyType::Vec4:
			return Property.GetRef<glm::vec4>(Component);
		case EPropertyType::Quat:
			return ToTypedValue(Property.GetRef<glm::quat>(Component));
		case EPropertyType::String:
			return Property.GetRef<std::string>(Component);
		case EPropertyType::Entity:
			return Property.GetRef<FEntity>(Component);
		case EPropertyType::Asset:
			return FAssetRef{Property.AssetType, Property.GetRef<uint32>(Component)};
		case EPropertyType::Enum:
		{
			const FEnumEntry* const Entry = Property.Enum->FindByValue(Property.GetEnumValue(Component));
			return Entry != nullptr ? Entry->Name : std::string();
		}
		default:
			PP_CHECKF(false, "This property has no value of its own");
			return false;
	}
}

bool SetTypedPropertyValue(const FPropertyInfo& Property, void* Component, const FDynamicValue& Value)
{
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			Property.GetRef<bool>(Component) = std::get<bool>(Value);
			return true;
		case EPropertyType::Int32:
			Property.GetRef<int32>(Component) = std::get<int32>(Value);
			return true;
		case EPropertyType::UInt32:
			Property.GetRef<uint32>(Component) = static_cast<uint32>(std::get<int32>(Value));
			return true;
		case EPropertyType::Float:
			Property.GetRef<float>(Component) = std::get<float>(Value);
			return true;
		case EPropertyType::Vec2:
			Property.GetRef<glm::vec2>(Component) = std::get<glm::vec2>(Value);
			return true;
		case EPropertyType::Vec3:
			Property.GetRef<glm::vec3>(Component) = Property.HasFlag(EPropertyFlags::Color)
														? glm::vec3(std::get<glm::vec4>(Value))
														: std::get<glm::vec3>(Value);
			return true;
		case EPropertyType::Vec4:
			Property.GetRef<glm::vec4>(Component) = std::get<glm::vec4>(Value);
			return true;
		case EPropertyType::Quat:
			Property.GetRef<glm::quat>(Component) = std::get<glm::quat>(ToMemberValue(Value, glm::quat()));
			return true;
		case EPropertyType::String:
			Property.GetRef<std::string>(Component) = std::get<std::string>(Value);
			return true;
		case EPropertyType::Entity:
			Property.GetRef<FEntity>(Component) = std::get<FEntity>(Value);
			return true;
		case EPropertyType::Asset:
			Property.GetRef<uint32>(Component) = std::get<FAssetRef>(Value).Id;
			return true;
		case EPropertyType::Enum:
		{
			const FEnumEntry* const Entry = Property.Enum->FindByName(std::get<std::string>(Value));
			if (Entry == nullptr)
			{
				return false;
			}
			Property.SetEnumValue(Component, Entry->Value);
			return true;
		}
		default:
			PP_CHECKF(false, "This property has no value of its own");
			return false;
	}
}
