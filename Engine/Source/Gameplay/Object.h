#pragma once

#include "Core/Reflection.h"
#include "Gameplay/ObjectMacros.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

class UClass;
class UObject;
class UWorld;

/** Generated for each UCLASS: reads its properties, private ones too. */
template <typename T>
struct TGeneratedClass;

/** What UPROPERTY says of a member. */
enum class EClassPropertyFlags : uint8
{
	None = 0,
	/** EditAnywhere: the editor shows it, and scenes keep values for it. */
	Edit = 1 << 0,
	/** EditAnywhere or VisibleAnywhere: tools read it while the game plays. */
	Visible = 1 << 1,
	/** Transient: saved games leave it out (USaveGame). */
	Transient = 1 << 2,
};

constexpr EClassPropertyFlags operator|(EClassPropertyFlags A, EClassPropertyFlags B)
{
	return static_cast<EClassPropertyFlags>(static_cast<uint8>(A) | static_cast<uint8>(B));
}

constexpr bool EnumHasAnyFlags(EClassPropertyFlags Flags, EClassPropertyFlags Test)
{
	return (static_cast<uint8>(Flags) & static_cast<uint8>(Test)) != 0;
}

/** One UPROPERTY of a class. Its functions take objects of that class, or of one deriving from it. */
struct FClassProperty
{
	/** The member's name, without the b of a bool: "Open" for bOpen. */
	std::string Name;
	std::string Description;
	EClassPropertyFlags Flags = EClassPropertyFlags::None;
	/**
	 * The member's value. Null for members without a dynamic form, pointers to components, which tools do not show
	 * whatever the flags say.
	 */
	FDynamicValue (*Get)(const UObject& Object) = nullptr;
	/**
	 * Sets the member; false, changing nothing, if Value has another type or names something the member cannot hold.
	 * World finds the actors and classes that values name. Null where Get is.
	 */
	bool (*Set)(UObject& Object, const FDynamicValue& Value, UWorld& World) = nullptr;
	/**
	 * Lists only, which have neither Get nor Set, as only saved games keep them (USaveGame): their elements, setting
	 * all of them as Set does, and an element to tell their type by.
	 */
	std::vector<FDynamicValue> (*GetList)(const UObject& Object) = nullptr;
	bool (*SetList)(UObject& Object, const std::vector<FDynamicValue>& Values, UWorld& World) = nullptr;
	FDynamicValue ListElement;
	/** Pointers to objects and lists of them only: makes those null whose object is being destroyed. */
	void (*ClearIfDestroyed)(UObject& Object) = nullptr;

	bool HasFlag(EClassPropertyFlags Flag) const { return EnumHasAnyFlags(Flags, Flag); }
};

/**
 * Whether the editor offers a class for entities, as UCLASS(Placeable) and UCLASS(NotPlaceable) say, after Unreal's.
 * Classes the game makes itself, such as game modes and controllers, are not placeable.
 */
enum class EClassPlacement : uint8
{
	/** As the base class is. */
	Inherit,
	Placeable,
	NotPlaceable,
};

/**
 * A class of gameplay objects: its name, its base class, its properties and how to make one. The header tool writes the
 * code that fills it in, from UCLASS and UPROPERTY; T::StaticClass() returns it.
 *
 * The program and a game module each have their own copy of the engine's classes (see FGameModule). Copies of one class
 * have the same name, and names are unique, so classes are compared by name.
 */
class UClass
{
public:
	using FCreateFunction = std::unique_ptr<UObject> (*)();

	/** Create is null for a class that cannot be made, because it is abstract. */
	UClass(std::string InName,
		   std::string InDescription,
		   std::string InHeader,
		   const UClass* InSuper,
		   FCreateFunction InCreate,
		   EClassPlacement InPlacement,
		   std::vector<FClassProperty> InProperties);
	~UClass();

	UClass(const UClass&) = delete;
	UClass& operator=(const UClass&) = delete;

	/** The C++ name without its A or U: "Door" for ADoor. */
	const std::string& GetName() const { return Name; }
	const std::string& GetDescription() const { return Description; }

	/** The header that declares it, as code includes it: "Gameplay/Actor.h", or "Door.h" in a game. */
	const std::string& GetHeader() const { return Header; }

	/** The base class, or null for UObject. */
	const UClass* GetSuperClass() const { return Super; }

	/** True for the class itself too. */
	bool IsChildOf(const UClass* Base) const;

	bool IsAbstract() const { return Create == nullptr; }

	/** The editor offers it for entities: it is not abstract, and neither it nor a base class is NotPlaceable, unless
	 * it or a class between them is Placeable. */
	bool IsPlaceable() const { return !IsAbstract() && bPlaceable; }

	/** Every property, the base class's first. */
	std::vector<const FClassProperty*> GetProperties() const;
	const FClassProperty* FindProperty(std::string_view PropertyName) const;

	/** Makes an object of the class. Not for an abstract class (checked). */
	std::unique_ptr<UObject> CreateObject() const;

	/** An object as the class makes it, outside any world, to read default values from. Not for an abstract class. */
	const UObject& GetDefaultObject() const;

private:
	std::string Name;
	std::string Description;
	std::string Header;
	const UClass* Super;
	FCreateFunction Create;
	bool bPlaceable;
	std::vector<FClassProperty> Properties;
	/** Made when first asked for. */
	mutable std::unique_ptr<UObject> DefaultObject;
};

/**
 * The base of gameplay classes, which the engine can make by name and read and set the properties of. Derive from
 * AActor or UActorComponent rather than from it.
 */
class UObject
{
public:
	UObject() = default;
	virtual ~UObject() = default;

	UObject(const UObject&) = delete;
	UObject& operator=(const UObject&) = delete;

	static const UClass* StaticClass();

	/** The class the object is of. Null in constructors. */
	const UClass* GetClass() const { return Class; }

	bool IsA(const UClass* Other) const { return Class != nullptr && Class->IsChildOf(Other); }

	template <typename T>
	bool IsA() const
	{
		return IsA(T::StaticClass());
	}

	/** True once the object is being destroyed. It still exists until the end of the update. */
	bool IsPendingKill() const { return bPendingKill; }

	/** Expires when the object is freed, for those who keep a pointer to it that may outlive it, as delegates do. */
	std::weak_ptr<const void> GetLifetime() const
	{
		if (Lifetime == nullptr)
		{
			Lifetime = std::make_shared<const uint8>(uint8{0});
		}
		return Lifetime;
	}

private:
	friend class UClass;
	friend class UWorld;

	const UClass* Class = nullptr;
	/** Made for the first who asks. */
	mutable std::shared_ptr<const void> Lifetime;
	bool bPendingKill = false;
};

/** True for an object that exists and is not being destroyed. */
inline bool IsValid(const UObject* Object)
{
	return Object != nullptr && !Object->IsPendingKill();
}

/** The object as a T, or null if it is none (or null). */
template <typename T>
T* Cast(UObject* Object)
{
	return Object != nullptr && Object->IsA(T::StaticClass()) ? static_cast<T*>(Object) : nullptr;
}

template <typename T>
const T* Cast(const UObject* Object)
{
	return Object != nullptr && Object->IsA(T::StaticClass()) ? static_cast<const T*>(Object) : nullptr;
}

/** A pointer member, as Unreal writes them. Mark it UPROPERTY, so that it becomes null when its object goes. */
template <typename T>
using TObjectPtr = T*;

/** A class that is T or derives from it, or none: such as what to spawn, chosen in the editor by name. */
template <typename T>
class TSubclassOf
{
public:
	TSubclassOf() = default;
	/** A class that is no T counts as none. */
	TSubclassOf(const UClass* InClass)
		: Class(InClass != nullptr && InClass->IsChildOf(T::StaticClass()) ? InClass : nullptr)
	{
	}

	const UClass* Get() const { return Class; }
	operator const UClass*() const { return Class; }
	const UClass* operator->() const { return Class; }

private:
	const UClass* Class = nullptr;
};
