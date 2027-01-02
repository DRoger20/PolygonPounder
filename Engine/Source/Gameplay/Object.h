#pragma once

#include "Core/Reflection.h"
#include "Gameplay/ObjectMacros.h"
#include "Gameplay/ValueType.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

class FClassRegistry;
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
	/** BlueprintReadOnly or BlueprintReadWrite: see FClassProperty::CanBlueprintsRead. */
	BlueprintRead = 1 << 3,
	BlueprintWrite = 1 << 4,
	/** A variable of a Blueprint, not a member in C++. */
	Blueprint = 1 << 5,
};

constexpr EClassPropertyFlags operator|(EClassPropertyFlags A, EClassPropertyFlags B)
{
	return static_cast<EClassPropertyFlags>(static_cast<uint8>(A) | static_cast<uint8>(B));
}

constexpr bool EnumHasAnyFlags(EClassPropertyFlags Flags, EClassPropertyFlags Test)
{
	return (static_cast<uint8>(Flags) & static_cast<uint8>(Test)) != 0;
}

/** Where what a value names is found: its actor, or its class. */
struct FPropertyContext
{
	/** Without a world there are no actors. */
	UWorld* World = nullptr;
	const FClassRegistry* Classes = nullptr;
};

/**
 * One UPROPERTY of a class, or one variable of a Blueprint. Its functions take objects of that class, or of one
 * deriving from it.
 */
struct FClassProperty
{
	/** The member's name, without the b of a bool: "Open" for bOpen. */
	std::string Name;
	std::string Description;
	EClassPropertyFlags Flags = EClassPropertyFlags::None;
	/** What it holds. Without meaning for pointers to components. */
	FValueType Type;
	/** Some value as Get gives it, or an element of a list, to tell by what the member's own type is. */
	FDynamicValue Example;
	/**
	 * The member's value. Null for members without a dynamic form, pointers to components, which tools do not show
	 * whatever the flags say.
	 */
	std::function<FDynamicValue(const UObject& Object)> Get;
	/**
	 * Sets the member; false, changing nothing, if Value has another type or names something the member cannot hold.
	 * Null where Get is.
	 */
	std::function<bool(UObject& Object, const FDynamicValue& Value, const FPropertyContext& Context)> Set;
	/**
	 * Lists only, which have neither Get nor Set, as only saved games and Blueprints keep them: their elements, and
	 * setting all of them as Set does.
	 */
	std::function<std::vector<FDynamicValue>(const UObject& Object)> GetList;
	std::function<bool(UObject& Object, const std::vector<FDynamicValue>& Values, const FPropertyContext& Context)>
		SetList;
	/** Pointers to objects and lists of them only: makes those null whose object is being destroyed. */
	void (*ClearIfDestroyed)(UObject& Object) = nullptr;

	bool HasFlag(EClassPropertyFlags Flag) const { return EnumHasAnyFlags(Flags, Flag); }

	/** Whether the nodes of Blueprints can use it: what the editor shows, and what says so itself. */
	bool CanBlueprintsRead() const
	{
		return (Get || GetList) &&
			   (HasFlag(EClassPropertyFlags::BlueprintRead) || HasFlag(EClassPropertyFlags::Visible));
	}
	bool CanBlueprintsWrite() const
	{
		return (Set || SetList) && (HasFlag(EClassPropertyFlags::BlueprintWrite) || HasFlag(EClassPropertyFlags::Edit));
	}
};

/** What UFUNCTION says of a function. */
enum class EClassFunctionFlags : uint8
{
	None = 0,
	/** BlueprintCallable or BlueprintPure: the nodes of Blueprints can call it. */
	Callable = 1 << 0,
	/** BlueprintPure: it changes nothing, and is called whenever somebody asks for what it gives. */
	Pure = 1 << 1,
	/** BlueprintImplementableEvent: C++ calls it, and a Blueprint says what happens then. */
	Event = 1 << 2,
	/** An event of a Blueprint's own, not a function in C++. */
	Blueprint = 1 << 3,
};

constexpr EClassFunctionFlags operator|(EClassFunctionFlags A, EClassFunctionFlags B)
{
	return static_cast<EClassFunctionFlags>(static_cast<uint8>(A) | static_cast<uint8>(B));
}

struct FFunctionParameter
{
	std::string Name;
	FValueType Type;
	/** As the C++ parameter holds it. */
	FDynamicValue Default;

	bool operator==(const FFunctionParameter&) const = default;
};

/** One UFUNCTION of a class that Blueprints have to do with, or one event of a Blueprint. */
struct FClassFunction
{
	std::string Name;
	std::string Description;
	EClassFunctionFlags Flags = EClassFunctionFlags::None;
	std::vector<FFunctionParameter> Parameters;
	/** Nothing for a function that returns nothing. */
	std::optional<FValueType> Result;
	/**
	 * Calls it on an object of the class, or of one deriving from it, with an argument for each parameter, of the type
	 * of its Default. False, without having called it, if one has another type or names something the parameter cannot
	 * be. OutResult gets what it returns; null if nobody wants to know.
	 */
	std::function<bool(
		UObject& Object, std::span<const FDynamicValue> Arguments, UWorld& World, FDynamicValue* OutResult)>
		Call;

	bool HasFlag(EClassFunctionFlags Flag) const { return (static_cast<uint8>(Flags) & static_cast<uint8>(Flag)) != 0; }
};

/**
 * What an object has of its Blueprint (FBlueprintInstance). Whoever runs the object tells it what happens. It is made
 * by the program and used by game modules too, which is why it is an interface.
 */
class IBlueprintInstance
{
public:
	virtual ~IBlueprintInstance() = default;

	/** Whether the Blueprint, or one it derives from, does something at an event. */
	virtual bool HasEvent(std::string_view Name) const = 0;
	/** Runs what follows an event; false if nothing does. */
	virtual bool CallEvent(std::string_view Name, std::span<const FDynamicValue> Arguments) = 0;
	/** Each frame, before the ticks: looks at the player's input, and lets time pass unless the game is paused. */
	virtual void Update(float DeltaSeconds, bool bGamePaused) = 0;
	/** The world ends, and the object does not, as it is the game instance: its timers were the world's. */
	virtual void OnWorldEnds() = 0;
};

/** What a class that is a Blueprint has behind it (FBlueprintClass). */
class IBlueprintClass
{
public:
	virtual ~IBlueprintClass() = default;

	virtual std::unique_ptr<IBlueprintInstance> MakeInstance(UObject& Object) const = 0;
	/** Gives a new object the values that the Blueprint has for the properties of its parents. */
	virtual void ApplyDefaults(UObject& Object) const = 0;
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
 * code that fills it in, from UCLASS, UPROPERTY and UFUNCTION; T::StaticClass() returns it. Others are made of
 * Blueprints, at run time.
 *
 * The program and a game module each have their own copy of the engine's classes (see FGameModule). Copies of one class
 * have the same name, and names are unique, so classes are compared by name.
 */
class UClass
{
public:
	using FCreateFunction = std::unique_ptr<UObject> (*)();

	/**
	 * A class of C++ code. Create is null for one that C++ cannot make, because it has functions without a body. No
	 * objects are made of an abstract class, but of a Blueprint that derives from it.
	 */
	UClass(std::string InName,
		   std::string InDescription,
		   std::string InHeader,
		   const UClass* InSuper,
		   FCreateFunction InCreate,
		   bool bInAbstract,
		   EClassPlacement InPlacement,
		   std::vector<FClassProperty> InProperties,
		   std::vector<FClassFunction> InFunctions);
	/**
	 * A class that is a Blueprint, of a file of the project. InSuper must be a class that Blueprints can derive from
	 * (checked), and live longer, as InBlueprint must.
	 */
	UClass(std::string InName,
		   std::string InDescription,
		   std::string InFile,
		   const UClass& InSuper,
		   const IBlueprintClass& InBlueprint,
		   std::vector<FClassProperty> InProperties,
		   std::vector<FClassFunction> InFunctions);
	~UClass();

	UClass(const UClass&) = delete;
	UClass& operator=(const UClass&) = delete;

	/** The C++ name without its A or U: "Door" for ADoor. A Blueprint's is that of its file. */
	const std::string& GetName() const { return Name; }
	const std::string& GetDescription() const { return Description; }

	/** The header that declares it, as code includes it: "Gameplay/Actor.h", or "Door.h" in a game. For a Blueprint,
	 * its file in the project. */
	const std::string& GetHeader() const { return Header; }

	/** What is behind a class that is a Blueprint, or null. */
	const IBlueprintClass* GetBlueprint() const { return Blueprint; }

	/** The base class, or null for UObject. */
	const UClass* GetSuperClass() const { return Super; }

	/** True for the class itself too. */
	bool IsChildOf(const UClass* Base) const;

	/** Whether no objects are made of it. */
	bool IsAbstract() const { return bAbstract; }

	/** Whether Blueprints can derive from it: its constructor can be called, be it abstract or not. */
	bool CanBeDerivedFrom() const { return Create != nullptr; }

	/** The editor offers it for entities: it is not abstract, and neither it nor a base class is NotPlaceable, unless
	 * it or a class between them is Placeable. */
	bool IsPlaceable() const { return !IsAbstract() && bPlaceable; }

	/** Every property, the base class's first. */
	std::vector<const FClassProperty*> GetProperties() const;
	const FClassProperty* FindProperty(std::string_view PropertyName) const;

	/** Every function that Blueprints have to do with, the base class's first. */
	std::vector<const FClassFunction*> GetFunctions() const;
	const FClassFunction* FindFunction(std::string_view FunctionName) const;

	/** Makes an object of the class. Not for an abstract class (checked). */
	std::unique_ptr<UObject> CreateObject() const;

	/**
	 * An object as the class makes it, outside any world, to read default values from. Of an abstract class only if it
	 * CanBeDerivedFrom (checked).
	 */
	const UObject& GetDefaultObject() const;

private:
	std::unique_ptr<UObject> MakeObject() const;

	std::string Name;
	std::string Description;
	std::string Header;
	const UClass* Super;
	FCreateFunction Create;
	const IBlueprintClass* Blueprint = nullptr;
	bool bAbstract;
	bool bPlaceable;
	std::vector<FClassProperty> Properties;
	std::vector<FClassFunction> Functions;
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

	/** What the object has of the Blueprint that its class is, or null if it is C++ alone. */
	IBlueprintInstance* GetBlueprint() { return Blueprint.get(); }
	const IBlueprintInstance* GetBlueprint() const { return Blueprint.get(); }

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
	std::unique_ptr<IBlueprintInstance> Blueprint;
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
