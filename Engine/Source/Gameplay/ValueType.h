#pragma once

#include "Core/Reflection.h"
#include "Gameplay/GameTypes.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

/** What kind of value a property or a parameter of a gameplay class has, or a pin of a Blueprint. */
enum class EValueKind : uint8
{
	/** None: what happens next. For the pins of Blueprints only. */
	Exec,
	Bool,
	Int,
	Float,
	Vector2D,
	Vector,
	/** Pitch, yaw and roll in degrees, as an FVector in a dynamic value. */
	Rotator,
	Color,
	String,
	/** An actor by its entity, or none. */
	Actor,
	/** A gameplay class by its name, or an empty one. */
	Class,
	Asset,
};

struct FValueType
{
	EValueKind Kind = EValueKind::Bool;
	/** For Asset only. */
	EAssetType Asset = EAssetType::Mesh;
	/** Any number of them. */
	bool bList = false;

	FValueType() = default;
	FValueType(EValueKind InKind) : Kind(InKind) {}
	FValueType(EAssetType InAsset) : Kind(EValueKind::Asset), Asset(InAsset) {}

	bool operator==(const FValueType&) const = default;
};

/** As Blueprints write types: "Float", "Sound" for an asset, "Actor[]" for a list. */
std::string LexToString(const FValueType& Type);
/** The type of such a name; nothing for others, and for "Exec". */
std::optional<FValueType> FindValueType(std::string_view Name);
/** Every type a variable can have, without the lists. */
const std::vector<FValueType>& GetValueTypes();

/** The type of a component's property; nothing for the scripts of an entity. Enums are the names of their entries. */
std::optional<FValueType> GetValueType(const FPropertyInfo& Property);

/** What a value of the type begins as: zero, an empty text, none. Of a list's elements for a list. */
FDynamicValue MakeDefaultValue(const FValueType& Type);

/** Whether a value of one type can be used where another is expected: a whole number as any number, most as text. */
bool CanConvertValue(const FValueType& From, const FValueType& To);
/** Makes that of it. Only if CanConvertValue (checked), and not for an actor as text, which needs its scene. */
FDynamicValue ConvertValue(const FDynamicValue& Value, const FValueType& From, const FValueType& To);

/**
 * Values as their types have them in Blueprints, and as the C++ member or parameter holds them, which can be a uint32
 * or an FQuat: Like is any value of the member.
 */
FDynamicValue ToTypedValue(FDynamicValue Value);
FDynamicValue ToMemberValue(FDynamicValue Value, const FDynamicValue& Like);

/** Reads or sets a component's property, with the value its type has (GetValueType, which must give one; checked). */
FDynamicValue GetTypedPropertyValue(const FPropertyInfo& Property, const void* Component);
/** False if it is an enum without an entry of that name. */
bool SetTypedPropertyValue(const FPropertyInfo& Property, void* Component, const FDynamicValue& Value);

namespace PPClassPrivate
{
template <typename T>
struct TIsAssetHandle : std::false_type
{
};

template <EAssetType InType>
struct TIsAssetHandle<TAssetHandle<InType>> : std::true_type
{
	static constexpr EAssetType Type = InType;
};
} // namespace PPClassPrivate

/** The type of values that C++ code calls T, which is one that a UPROPERTY can have, or TSubclassOf. */
template <typename T>
FValueType MakeValueType()
{
	if constexpr (std::is_same_v<T, bool>)
	{
		return EValueKind::Bool;
	}
	else if constexpr (std::is_same_v<T, int32> || std::is_same_v<T, uint32>)
	{
		return EValueKind::Int;
	}
	else if constexpr (std::is_same_v<T, float>)
	{
		return EValueKind::Float;
	}
	else if constexpr (std::is_same_v<T, FVector2D>)
	{
		return EValueKind::Vector2D;
	}
	else if constexpr (std::is_same_v<T, FVector>)
	{
		return EValueKind::Vector;
	}
	else if constexpr (std::is_same_v<T, FVector4>)
	{
		return EValueKind::Color;
	}
	else if constexpr (std::is_same_v<T, FRotator> || std::is_same_v<T, FQuat>)
	{
		return EValueKind::Rotator;
	}
	else if constexpr (std::is_same_v<T, FString>)
	{
		return EValueKind::String;
	}
	else if constexpr (std::is_same_v<T, FEntity> || std::is_pointer_v<T>)
	{
		return EValueKind::Actor;
	}
	else if constexpr (PPClassPrivate::TIsAssetHandle<T>::value)
	{
		return PPClassPrivate::TIsAssetHandle<T>::Type;
	}
	else
	{
		return EValueKind::Class;
	}
}
