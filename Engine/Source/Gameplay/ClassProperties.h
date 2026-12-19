#pragma once

#include "Gameplay/Actor.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"
#include "Gameplay/World.h"

#include <type_traits>
#include <utility>

// How UPROPERTY members are read and set as dynamic values. For the code the header tool writes, which includes every
// header of a module, so the classes members point to are complete here.

namespace PPClassPrivate
{
template <typename T, typename TVariant>
struct TIsAlternative;

template <typename T, typename... TTypes>
struct TIsAlternative<T, std::variant<TTypes...>> : std::bool_constant<(std::is_same_v<T, TTypes> || ...)>
{
};

template <typename T>
struct TIsAssetHandle : std::false_type
{
};

template <EAssetType InType>
struct TIsAssetHandle<TAssetHandle<InType>> : std::true_type
{
	static constexpr EAssetType Type = InType;
};

template <typename T>
struct TIsSubclassOf : std::false_type
{
};

template <typename T>
struct TIsSubclassOf<TSubclassOf<T>> : std::true_type
{
};

template <typename T>
inline constexpr bool bIsObjectPointer =
	std::is_pointer_v<T> && std::is_base_of_v<UObject, std::remove_cv_t<std::remove_pointer_t<T>>>;

template <typename T>
inline constexpr bool bIsActorPointer =
	std::is_pointer_v<T> && std::is_base_of_v<AActor, std::remove_cv_t<std::remove_pointer_t<T>>>;

/** Whether members of type T have a dynamic form. */
template <typename T>
inline constexpr bool bHasValue = TIsAlternative<T, FDynamicValue>::value || std::is_same_v<T, FRotator> ||
								  TIsAssetHandle<T>::value || TIsSubclassOf<T>::value || bIsActorPointer<T>;

template <typename T>
FDynamicValue ReadMember(const T& Member)
{
	if constexpr (std::is_same_v<T, FRotator>)
	{
		return FVector(Member.Pitch, Member.Yaw, Member.Roll);
	}
	else if constexpr (TIsAssetHandle<T>::value)
	{
		return FAssetRef{TIsAssetHandle<T>::Type, Member.Id};
	}
	else if constexpr (TIsSubclassOf<T>::value)
	{
		return Member.Get() != nullptr ? Member.Get()->GetName() : std::string();
	}
	else if constexpr (bIsActorPointer<T>)
	{
		return Member != nullptr ? Member->GetEntity() : NullEntity;
	}
	else
	{
		return Member;
	}
}

template <typename T>
bool WriteMember(T& Member, const FDynamicValue& Value, UWorld& World)
{
	if constexpr (std::is_same_v<T, FRotator>)
	{
		const FVector* Angles = std::get_if<FVector>(&Value);
		if (Angles == nullptr)
		{
			return false;
		}
		Member = FRotator(Angles->x, Angles->y, Angles->z);
		return true;
	}
	else if constexpr (TIsAssetHandle<T>::value)
	{
		const FAssetRef* Asset = std::get_if<FAssetRef>(&Value);
		if (Asset == nullptr || Asset->Type != TIsAssetHandle<T>::Type)
		{
			return false;
		}
		Member.Id = Asset->Id;
		return true;
	}
	else if constexpr (TIsSubclassOf<T>::value)
	{
		const std::string* Name = std::get_if<std::string>(&Value);
		const T Class = Name != nullptr ? T(World.GetClasses().Find(*Name)) : T();
		if (Name == nullptr || (!Name->empty() && Class.Get() == nullptr))
		{
			return false;
		}
		Member = Class;
		return true;
	}
	else if constexpr (bIsActorPointer<T>)
	{
		const FEntity* Entity = std::get_if<FEntity>(&Value);
		if (Entity == nullptr)
		{
			return false;
		}
		const T Actor = Cast<std::remove_pointer_t<T>>(World.GetActor(*Entity));
		if (Actor == nullptr && !Entity->IsNull())
		{
			return false;
		}
		Member = Actor;
		return true;
	}
	else
	{
		const T* Typed = std::get_if<T>(&Value);
		if (Typed == nullptr)
		{
			return false;
		}
		Member = *Typed;
		return true;
	}
}
} // namespace PPClassPrivate

/** Refuses members of types that cannot be properties. Generated code has it on the line of the member's UPROPERTY. */
#define PP_CHECK_PROPERTY_TYPE(Class, Member)                                                                          \
	static_assert(                                                                                                     \
		PPClassPrivate::bHasValue<decltype(Class::Member)> ||                                                          \
			PPClassPrivate::bIsObjectPointer<decltype(Class::Member)>,                                                 \
		"A UPROPERTY cannot have this type. These can: bool, int32, uint32, float, FVector2D, FVector, FVector4, "     \
		"FQuat, FRotator, FString, FEntity, FMeshAsset, FTextureAsset, FEnvironmentAsset, FSoundAsset, "               \
		"FFontAsset, FSkeletonAsset, FAnimationAsset, TSubclassOf, and pointers to actors and components")

/** Describes one member for a UClass. */
template <auto Member>
FClassProperty MakeClassProperty(std::string Name, std::string Description, EClassPropertyFlags Flags)
{
	using FClass = typename TMemberPointerTraits<decltype(Member)>::FClass;
	using FField = typename TMemberPointerTraits<decltype(Member)>::FField;
	FClassProperty Property;
	Property.Name = std::move(Name);
	Property.Description = std::move(Description);
	Property.Flags = Flags;
	if constexpr (PPClassPrivate::bHasValue<FField>)
	{
		Property.Get = [](const UObject& Object)
		{ return PPClassPrivate::ReadMember(static_cast<const FClass&>(Object).*Member); };
		Property.Set = [](UObject& Object, const FDynamicValue& Value, UWorld& World)
		{ return PPClassPrivate::WriteMember(static_cast<FClass&>(Object).*Member, Value, World); };
	}
	if constexpr (PPClassPrivate::bIsObjectPointer<FField>)
	{
		Property.ClearIfDestroyed = [](UObject& Object)
		{
			FField& Pointer = static_cast<FClass&>(Object).*Member;
			if (Pointer != nullptr && Pointer->IsPendingKill())
			{
				Pointer = nullptr;
			}
		};
	}
	return Property;
}

/** How objects of class T are made, or null if they cannot be. */
template <typename T, bool bAbstract>
UClass::FCreateFunction GetCreateFunction()
{
	if constexpr (bAbstract || std::is_abstract_v<T>)
	{
		return nullptr;
	}
	else
	{
		static_assert(std::is_default_constructible_v<T>, "A UCLASS needs a public constructor without parameters");
		return []() -> std::unique_ptr<UObject> { return std::make_unique<T>(); };
	}
}
