#pragma once

#include "Core/Assert.h"
#include "Core/CoreTypes.h"
#include "Core/Entity.h"
#include "Core/Registry.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

/** Kinds of value a reflected property can hold. */
enum class EPropertyType : uint8
{
	Bool,
	Int32,
	UInt32,
	Float,
	Vec2,
	Vec3,
	Vec4,
	/** glm::quat, written as [x, y, z, w]. */
	Quat,
	String,
	/** A registered enum, written by entry name. */
	Enum,
	/** A reference to another entity. */
	Entity,
	/** A uint32 runtime asset id (mesh, texture, ...), written as a stable path when an asset resolver is available. */
	Asset,
	/**
	 * The scripts of an entity: std::vector<FScriptEntry>, each a class name and its fields (FScriptField). With
	 * EPropertyFlags::Native the classes are C++ ones, otherwise C# ones.
	 */
	Scripts,
};

/** What an asset property refers to. */
enum class EAssetType : uint8
{
	Mesh,
	Texture,
	Environment,
	Sound,
	Font,
	Skeleton,
	Animation,
	Landscape,
	Material,
};

/** How many asset types there are. */
inline constexpr size_t NumAssetTypes = static_cast<size_t>(EAssetType::Material) + 1;

const char* LexToString(EPropertyType Type);
const char* LexToString(EAssetType Type);

/** Parse the names LexToString returns. Return false, leaving OutType alone, for any other text. */
bool LexFromString(std::string_view Text, EPropertyType& OutType);
bool LexFromString(std::string_view Text, EAssetType& OutType);

/** The invalid value of every asset id type (InvalidMeshId, InvalidSoundId, ...). */
inline constexpr uint32 InvalidAssetId = 0xFFFFFFFFu;

/** An asset id together with the kind of asset, for values whose type is only known at run time. */
struct FAssetRef
{
	EAssetType Type = EAssetType::Mesh;
	uint32 Id = InvalidAssetId;

	bool operator==(const FAssetRef&) const = default;
};

/**
 * A value whose type is chosen at run time, such as a field of a C# script or a UPROPERTY of a C++ class. Each
 * alternative is the storage type of
 * one property type, in EPropertyType order: Bool, Int32, UInt32, Float, Vec2, Vec3, Vec4, Quat, String, Entity and
 * Asset. Enums and script fields have no dynamic form.
 */
using FDynamicValue = std::
	variant<bool, int32, uint32, float, glm::vec2, glm::vec3, glm::vec4, glm::quat, std::string, FEntity, FAssetRef>;

/** The property type a dynamic value holds. */
EPropertyType GetDynamicValueType(const FDynamicValue& Value);

/**
 * A default value of the given type (false, zero, an identity rotation, an empty string, the null entity or no
 * asset of AssetType), or nothing for Enum and Scripts, which have no dynamic form.
 */
std::optional<FDynamicValue> MakeDynamicValue(EPropertyType Type, EAssetType AssetType = EAssetType::Mesh);

enum class EPropertyFlags : uint8
{
	None = 0,
	/** A Vec3 or Vec4 that is a colour (editors show a colour picker). */
	Color = 1 << 0,
	/** Runtime state that is reflected for tools and scripts but never saved. */
	Transient = 1 << 1,
	/** A UInt32 that is a set of 32 things, one for each bit (editors show a list of them to tick). */
	Bits = 1 << 2,
	/** Scripts that are C++ gameplay classes (FActorClassComponent). */
	Native = 1 << 3,
	/** A String that may have several lines (editors show a field in which Enter starts a new one). */
	MultiLine = 1 << 4,
	/** A String that names a bone of the closest AnimationPlayer above the entity (editors offer the ones it has). */
	Bone = 1 << 5,
	/** A String that names a C++ game mode, or None (editors offer the ones the game has). */
	GameMode = 1 << 6,
	/** A String that is the path of a scene file in the project (editors take one from the Content Browser). */
	SceneFile = 1 << 7,
};

constexpr EPropertyFlags operator|(EPropertyFlags A, EPropertyFlags B)
{
	return static_cast<EPropertyFlags>(static_cast<uint8>(A) | static_cast<uint8>(B));
}

constexpr bool EnumHasAnyFlags(EPropertyFlags Flags, EPropertyFlags Test)
{
	return (static_cast<uint8>(Flags) & static_cast<uint8>(Test)) != 0;
}

/** Maps a C++ field type to its EPropertyType. Enums and assets are handled separately. */
template <typename T>
struct TPropertyTypeOf;

// clang-format off
template <> struct TPropertyTypeOf<bool> { static constexpr EPropertyType Value = EPropertyType::Bool; };
template <> struct TPropertyTypeOf<int32> { static constexpr EPropertyType Value = EPropertyType::Int32; };
template <> struct TPropertyTypeOf<uint32> { static constexpr EPropertyType Value = EPropertyType::UInt32; };
template <> struct TPropertyTypeOf<float> { static constexpr EPropertyType Value = EPropertyType::Float; };
template <> struct TPropertyTypeOf<glm::vec2> { static constexpr EPropertyType Value = EPropertyType::Vec2; };
template <> struct TPropertyTypeOf<glm::vec3> { static constexpr EPropertyType Value = EPropertyType::Vec3; };
template <> struct TPropertyTypeOf<glm::vec4> { static constexpr EPropertyType Value = EPropertyType::Vec4; };
template <> struct TPropertyTypeOf<glm::quat> { static constexpr EPropertyType Value = EPropertyType::Quat; };
template <> struct TPropertyTypeOf<std::string> { static constexpr EPropertyType Value = EPropertyType::String; };
template <> struct TPropertyTypeOf<FEntity> { static constexpr EPropertyType Value = EPropertyType::Entity; };
// clang-format on

/** The id of a reflected type that is not a component (an enum); as GetComponentTypeId, the same in every image. */
template <typename T>
uint32 GetReflectedTypeId()
{
	static const uint32 TypeId = FTypeIds::GetReflectedTypeId(typeid(T));
	return TypeId;
}

struct FEnumEntry
{
	std::string Name;
	int64 Value = 0;
};

struct FEnumInfo
{
	std::string Name;
	std::vector<FEnumEntry> Entries;
	/** Identifies the C++ enum across registries (GetReflectedTypeId), as ComponentTypeId does for components. */
	uint32 TypeId = 0;

	const FEnumEntry* FindByName(std::string_view EntryName) const;
	const FEnumEntry* FindByValue(int64 Value) const;
};

/** One reflected data member of a component. */
struct FPropertyInfo
{
	std::string Name;
	std::string Description;
	EPropertyType Type = EPropertyType::Bool;
	EPropertyFlags Flags = EPropertyFlags::None;
	/** Asset properties only. */
	EAssetType AssetType = EAssetType::Mesh;
	/** Enum properties only: the entries, and the size in bytes and signedness of the stored integer. */
	const FEnumInfo* Enum = nullptr;
	uint8 EnumSize = 0;
	bool bEnumSigned = false;
	/** Returns the address of this property inside a component instance. */
	void* (*Access)(void* Component) = nullptr;

	bool HasFlag(EPropertyFlags Flag) const { return EnumHasAnyFlags(Flags, Flag); }

	/** Typed access. T must be the property's storage type (uint32 for assets); checked. */
	template <typename T>
	T& GetRef(void* Component) const
	{
		PP_CHECKF(IsStoredAs<T>(), "Property accessed with the wrong type");
		return *static_cast<T*>(Access(Component));
	}

	template <typename T>
	const T& GetRef(const void* Component) const
	{
		PP_CHECKF(IsStoredAs<T>(), "Property accessed with the wrong type");
		return *static_cast<const T*>(Access(const_cast<void*>(Component)));
	}

	/** Enum properties: the stored value as an integer. */
	int64 GetEnumValue(const void* Component) const;
	/** Enum properties: stores Value, which must be one of the enum's entries (checked). */
	void SetEnumValue(void* Component, int64 Value) const;

private:
	template <typename T>
	bool IsStoredAs() const
	{
		if constexpr (std::is_same_v<T, uint32>)
		{
			return Type == EPropertyType::UInt32 || Type == EPropertyType::Asset;
		}
		else
		{
			return Type == TPropertyTypeOf<T>::Value;
		}
	}
};

/** A reflected component type: its properties plus type erased access to it in a registry. */
struct FComponentTypeInfo
{
	/** Stable name used in files, the editor and scripts, e.g. "RigidBody". */
	std::string Name;
	std::string Description;
	uint32 ComponentTypeId = 0;
	std::vector<FPropertyInfo> Properties;

	bool (*HasFn)(const FRegistry&, FEntity) = nullptr;
	void* (*FindFn)(FRegistry&, FEntity) = nullptr;
	void* (*FindOrAddFn)(FRegistry&, FEntity) = nullptr;
	void (*RemoveFn)(FRegistry&, FEntity) = nullptr;

	const FPropertyInfo* FindProperty(std::string_view PropertyName) const;

	bool Has(const FRegistry& Registry, FEntity Entity) const { return HasFn(Registry, Entity); }

	void* Find(FRegistry& Registry, FEntity Entity) const { return FindFn(Registry, Entity); }

	const void* Find(const FRegistry& Registry, FEntity Entity) const
	{
		return FindFn(const_cast<FRegistry&>(Registry), Entity);
	}

	/** Returns the entity's component, adding a default constructed one first if needed. Entity must be valid. */
	void* FindOrAdd(FRegistry& Registry, FEntity Entity) const { return FindOrAddFn(Registry, Entity); }

	void Remove(FRegistry& Registry, FEntity Entity) const { RemoveFn(Registry, Entity); }
};

template <typename T>
struct TMemberPointerTraits;

template <typename TClass, typename TField>
struct TMemberPointerTraits<TField TClass::*>
{
	using FClass = TClass;
	using FField = TField;
};

class FTypeRegistry;

/** Fluent helper returned by FTypeRegistry::RegisterComponent to describe the component's properties. */
template <typename TComponent>
class TComponentTypeBuilder
{
public:
	TComponentTypeBuilder(const FTypeRegistry& InTypes, FComponentTypeInfo& InInfo) : Types(InTypes), Info(InInfo) {}

	/**
	 * Reflects a data member: Property<&FFooComponent::Bar>("Bar", "What it does"). Enum members need their enum
	 * registered first. Property names must be unique within the component.
	 */
	template <auto Member>
	TComponentTypeBuilder&
	Property(std::string Name, std::string Description = {}, EPropertyFlags Flags = EPropertyFlags::None);

	/** Reflects a uint32 member holding a runtime asset id. */
	template <auto Member>
	TComponentTypeBuilder& AssetProperty(std::string Name, EAssetType AssetType, std::string Description = {});

	/**
	 * Reflects a member of one element of an array of structs, which has a name of its own:
	 * ElementProperty<&FFooComponent::Bars, 0, &FBar::Size>("Bar1Size", "How large the first is").
	 */
	template <auto Array, size_t Index, auto Member>
	TComponentTypeBuilder&
	ElementProperty(std::string Name, std::string Description = {}, EPropertyFlags Flags = EPropertyFlags::None);
	template <auto Array, size_t Index, auto Member>
	TComponentTypeBuilder& ElementAssetProperty(std::string Name, EAssetType AssetType, std::string Description = {});

private:
	FPropertyInfo&
	AddProperty(std::string&& Name, std::string&& Description, EPropertyFlags Flags, void* (*Access)(void* Component));
	template <typename FField>
	void SetType(FPropertyInfo& Property);
	/** The addresses of a member, and of one of an array's element, in a component. */
	template <auto Member>
	static void* AccessMember(void* Component);
	template <auto Array, size_t Index, auto Member>
	static void* AccessElement(void* Component);

	const FTypeRegistry& Types;
	FComponentTypeInfo& Info;
};

/**
 * Describes component types and enums so tools can work with them without knowing them at compile time: scene and
 * prefab serialisation, the editor's inspector, the scripting bindings and the agent control API all go through
 * it. Registration happens once at startup (see RegisterEngineTypes); lookups never allocate. Pointers to the
 * returned infos stay valid for the registry's lifetime.
 */
class FTypeRegistry
{
public:
	/** Registers an enum with every entry it may hold. Names must be unique. */
	template <typename TEnum>
	const FEnumInfo& RegisterEnum(std::string Name, std::initializer_list<std::pair<const char*, TEnum>> Entries)
	{
		static_assert(std::is_enum_v<TEnum>, "RegisterEnum needs an enum type");
		PP_CHECKF(FindEnum<TEnum>() == nullptr, "Enum type registered twice");
		auto Info = std::make_unique<FEnumInfo>();
		Info->Name = std::move(Name);
		for (const auto& [EntryName, Value] : Entries)
		{
			PP_CHECKF(Info->FindByName(EntryName) == nullptr, "Duplicate enum entry name");
			Info->Entries.push_back({EntryName, static_cast<int64>(Value)});
		}
		return AddEnum(GetReflectedTypeId<TEnum>(), std::move(Info));
	}

	template <typename TEnum>
	const FEnumInfo* FindEnum() const
	{
		const uint32 TypeId = GetReflectedTypeId<TEnum>();
		return TypeId < EnumsByTypeId.size() ? EnumsByTypeId[TypeId] : nullptr;
	}

	const FEnumInfo* FindEnum(std::string_view Name) const;

	/** Registers a component type under a stable Name (no "F" prefix or "Component" suffix, e.g. "RigidBody"). */
	template <typename TComponent>
	TComponentTypeBuilder<TComponent> RegisterComponent(std::string Name, std::string Description = {})
	{
		static_assert(std::is_default_constructible_v<TComponent>, "Reflected components need a default constructor");
		const uint32 ComponentTypeId = GetComponentTypeId<TComponent>();
		PP_CHECKF(FindComponentTypeById(ComponentTypeId) == nullptr, "Component type registered twice");

		auto Info = std::make_unique<FComponentTypeInfo>();
		Info->Name = std::move(Name);
		Info->Description = std::move(Description);
		Info->ComponentTypeId = ComponentTypeId;
		Info->HasFn = [](const FRegistry& Registry, FEntity Entity)
		{ return Registry.HasComponent<TComponent>(Entity); };
		Info->FindFn = [](FRegistry& Registry, FEntity Entity) -> void*
		{ return Registry.FindComponent<TComponent>(Entity); };
		Info->FindOrAddFn = [](FRegistry& Registry, FEntity Entity) -> void*
		{
			if (TComponent* Existing = Registry.FindComponent<TComponent>(Entity))
			{
				return Existing;
			}
			return &Registry.AddComponent<TComponent>(Entity);
		};
		Info->RemoveFn = [](FRegistry& Registry, FEntity Entity) { Registry.RemoveComponent<TComponent>(Entity); };
		return TComponentTypeBuilder<TComponent>(*this, AddComponentType(std::move(Info)));
	}

	const FComponentTypeInfo* FindComponentType(std::string_view Name) const;

	template <typename TComponent>
	const FComponentTypeInfo* FindComponentType() const
	{
		return FindComponentTypeById(GetComponentTypeId<TComponent>());
	}

	const FComponentTypeInfo* FindComponentTypeById(uint32 ComponentTypeId) const;

	/** Every registered component type, in registration order. */
	const std::vector<std::unique_ptr<FComponentTypeInfo>>& GetComponentTypes() const { return ComponentTypes; }

	/** Every registered enum, in registration order. */
	const std::vector<std::unique_ptr<FEnumInfo>>& GetEnums() const { return Enums; }

private:
	const FEnumInfo& AddEnum(uint32 TypeId, std::unique_ptr<FEnumInfo> Info);
	FComponentTypeInfo& AddComponentType(std::unique_ptr<FComponentTypeInfo> Info);

	std::vector<std::unique_ptr<FComponentTypeInfo>> ComponentTypes;
	std::vector<const FComponentTypeInfo*> ComponentTypesById;
	std::vector<std::unique_ptr<FEnumInfo>> Enums;
	std::vector<const FEnumInfo*> EnumsByTypeId;
};

template <typename TComponent>
template <auto Member>
void* TComponentTypeBuilder<TComponent>::AccessMember(void* Component)
{
	using FTraits = TMemberPointerTraits<decltype(Member)>;
	static_assert(std::is_base_of_v<typename FTraits::FClass, TComponent>, "Member belongs to another type");
	return &(static_cast<TComponent*>(Component)->*Member);
}

template <typename TComponent>
template <auto Array, size_t Index, auto Member>
void* TComponentTypeBuilder<TComponent>::AccessElement(void* Component)
{
	using FTraits = TMemberPointerTraits<decltype(Array)>;
	static_assert(std::is_base_of_v<typename FTraits::FClass, TComponent>, "Array belongs to another type");
	static_assert(Index < std::tuple_size_v<typename FTraits::FField>, "The array has no such element");
	return &((static_cast<TComponent*>(Component)->*Array)[Index].*Member);
}

template <typename TComponent>
FPropertyInfo& TComponentTypeBuilder<TComponent>::AddProperty(std::string&& Name,
															  std::string&& Description,
															  EPropertyFlags Flags,
															  void* (*Access)(void* Component))
{
	PP_CHECKF(!Name.empty(), "Property names cannot be empty");
	PP_CHECKF(Info.FindProperty(Name) == nullptr, "Duplicate property name");
	FPropertyInfo& Property = Info.Properties.emplace_back();
	Property.Name = std::move(Name);
	Property.Description = std::move(Description);
	Property.Flags = Flags;
	Property.Access = Access;
	return Property;
}

template <typename TComponent>
template <typename FField>
void TComponentTypeBuilder<TComponent>::SetType(FPropertyInfo& Property)
{
	if constexpr (std::is_enum_v<FField>)
	{
		Property.Type = EPropertyType::Enum;
		Property.Enum = Types.template FindEnum<FField>();
		PP_CHECKF(Property.Enum != nullptr, "Register the enum before a property that uses it");
		Property.EnumSize = static_cast<uint8>(sizeof(FField));
		Property.bEnumSigned = std::is_signed_v<std::underlying_type_t<FField>>;
	}
	else
	{
		Property.Type = TPropertyTypeOf<FField>::Value;
	}
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::Color) || Property.Type == EPropertyType::Vec3 ||
				  Property.Type == EPropertyType::Vec4,
			  "Only Vec3 and Vec4 properties can be colours");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::Bits) || Property.Type == EPropertyType::UInt32,
			  "Only UInt32 properties can be sets of bits");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::Native) || Property.Type == EPropertyType::Scripts,
			  "Only Scripts properties can hold C++ classes");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::MultiLine) || Property.Type == EPropertyType::String,
			  "Only String properties can have several lines");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::Bone) || Property.Type == EPropertyType::String,
			  "Only String properties can name a bone");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::GameMode) || Property.Type == EPropertyType::String,
			  "Only String properties can name a game mode");
	PP_CHECKF(!Property.HasFlag(EPropertyFlags::SceneFile) || Property.Type == EPropertyType::String,
			  "Only String properties can name a scene file");
}

template <typename TComponent>
template <auto Member>
TComponentTypeBuilder<TComponent>&
TComponentTypeBuilder<TComponent>::Property(std::string Name, std::string Description, EPropertyFlags Flags)
{
	SetType<typename TMemberPointerTraits<decltype(Member)>::FField>(
		AddProperty(std::move(Name), std::move(Description), Flags, &AccessMember<Member>));
	return *this;
}

template <typename TComponent>
template <auto Array, size_t Index, auto Member>
TComponentTypeBuilder<TComponent>&
TComponentTypeBuilder<TComponent>::ElementProperty(std::string Name, std::string Description, EPropertyFlags Flags)
{
	SetType<typename TMemberPointerTraits<decltype(Member)>::FField>(
		AddProperty(std::move(Name), std::move(Description), Flags, &AccessElement<Array, Index, Member>));
	return *this;
}

template <typename TComponent>
template <auto Member>
TComponentTypeBuilder<TComponent>&
TComponentTypeBuilder<TComponent>::AssetProperty(std::string Name, EAssetType AssetType, std::string Description)
{
	static_assert(std::is_same_v<typename TMemberPointerTraits<decltype(Member)>::FField, uint32>,
				  "Asset properties hold uint32 asset ids");
	FPropertyInfo& Property =
		AddProperty(std::move(Name), std::move(Description), EPropertyFlags::None, &AccessMember<Member>);
	Property.Type = EPropertyType::Asset;
	Property.AssetType = AssetType;
	return *this;
}

template <typename TComponent>
template <auto Array, size_t Index, auto Member>
TComponentTypeBuilder<TComponent>&
TComponentTypeBuilder<TComponent>::ElementAssetProperty(std::string Name, EAssetType AssetType, std::string Description)
{
	static_assert(std::is_same_v<typename TMemberPointerTraits<decltype(Member)>::FField, uint32>,
				  "Asset properties hold uint32 asset ids");
	FPropertyInfo& Property = AddProperty(
		std::move(Name), std::move(Description), EPropertyFlags::None, &AccessElement<Array, Index, Member>);
	Property.Type = EPropertyType::Asset;
	Property.AssetType = AssetType;
	return *this;
}
