#pragma once

#include "Gameplay/Actor.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"
#include "Gameplay/World.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// How UPROPERTY members are read and set as dynamic values, and UFUNCTION functions called with them. For the code the
// header tool writes, which includes every header of a module, so the classes members point to are complete here.

namespace PPClassPrivate
{
template <typename T, typename TVariant>
struct TIsAlternative;

template <typename T, typename... TTypes>
struct TIsAlternative<T, std::variant<TTypes...>> : std::bool_constant<(std::is_same_v<T, TTypes> || ...)>
{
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

/** The type of a list's elements, and whether T is a list of values with a dynamic form or of pointers to objects. */
template <typename T>
struct TListElement
{
	static constexpr bool bIsList = false;
};

template <typename T>
struct TListElement<TArray<T>>
{
	using FElement = T;
	static constexpr bool bIsList = bHasValue<T> || bIsObjectPointer<T>;
};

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
bool WriteMember(T& Member, const FDynamicValue& Value, const FPropertyContext& Context)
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
		const T Class = Name != nullptr && Context.Classes != nullptr ? T(Context.Classes->Find(*Name)) : T();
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
		const T Actor =
			Context.World != nullptr ? Cast<std::remove_pointer_t<T>>(Context.World->GetActor(*Entity)) : nullptr;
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

/** Makes a pointer to an object null if the object is being destroyed. */
template <typename T>
void ClearPointer(T& Pointer)
{
	if (Pointer != nullptr && Pointer->IsPendingKill())
	{
		Pointer = nullptr;
	}
}
} // namespace PPClassPrivate

/**
 * Refuses members of types that cannot be properties. Generated code has it on the line of the member's UPROPERTY;
 * bShown is whether that asks for the editor and tools to show it.
 */
#define PP_CHECK_PROPERTY_TYPE(Class, Member, bShown)                                                                  \
	static_assert(                                                                                                     \
		PPClassPrivate::bHasValue<decltype(Class::Member)> ||                                                          \
			PPClassPrivate::bIsObjectPointer<decltype(Class::Member)> ||                                               \
			PPClassPrivate::TListElement<decltype(Class::Member)>::bIsList,                                            \
		"A UPROPERTY cannot have this type. These can: bool, int32, uint32, float, FVector2D, FVector, FVector4, "     \
		"FQuat, FRotator, FString, FEntity, FMeshAsset, FTextureAsset, FEnvironmentAsset, FSoundAsset, "               \
		"FFontAsset, FSkeletonAsset, FAnimationAsset, TSubclassOf, pointers to actors and components, and "            \
		"TArrays of these");                                                                                           \
	static_assert(!(bShown) || !PPClassPrivate::TListElement<decltype(Class::Member)>::bIsList,                        \
				  "The editor does not show lists: a TArray is UPROPERTY() without anything in it")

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
		Property.Type = MakeValueType<FField>();
		Property.Example = PPClassPrivate::ReadMember<FField>(FField{});
		Property.Get = [](const UObject& Object)
		{ return PPClassPrivate::ReadMember(static_cast<const FClass&>(Object).*Member); };
		Property.Set = [](UObject& Object, const FDynamicValue& Value, const FPropertyContext& Context)
		{ return PPClassPrivate::WriteMember(static_cast<FClass&>(Object).*Member, Value, Context); };
	}
	if constexpr (PPClassPrivate::TListElement<FField>::bIsList)
	{
		using FElement = typename PPClassPrivate::TListElement<FField>::FElement;
		if constexpr (PPClassPrivate::bHasValue<FElement>)
		{
			Property.Type = MakeValueType<FElement>();
			Property.Type.bList = true;
			Property.Example = PPClassPrivate::ReadMember<FElement>(FElement{});
			Property.GetList = [](const UObject& Object)
			{
				std::vector<FDynamicValue> Values;
				for (const auto& Element : static_cast<const FClass&>(Object).*Member)
				{
					Values.push_back(PPClassPrivate::ReadMember<FElement>(Element));
				}
				return Values;
			};
			Property.SetList =
				[](UObject& Object, const std::vector<FDynamicValue>& Values, const FPropertyContext& Context)
			{
				FField Elements;
				for (const FDynamicValue& Value : Values)
				{
					FElement Element{};
					if (!PPClassPrivate::WriteMember(Element, Value, Context))
					{
						return false;
					}
					Elements.push_back(std::move(Element));
				}
				static_cast<FClass&>(Object).*Member = std::move(Elements);
				return true;
			};
		}
		if constexpr (PPClassPrivate::bIsObjectPointer<FElement>)
		{
			Property.ClearIfDestroyed = [](UObject& Object)
			{
				for (FElement& Pointer : static_cast<FClass&>(Object).*Member)
				{
					PPClassPrivate::ClearPointer(Pointer);
				}
			};
		}
	}
	if constexpr (PPClassPrivate::bIsObjectPointer<FField>)
	{
		Property.ClearIfDestroyed = [](UObject& Object)
		{ PPClassPrivate::ClearPointer(static_cast<FClass&>(Object).*Member); };
	}
	return Property;
}

namespace PPClassPrivate
{
/** What is kept of a parameter of type T: a pointer that it only reads through is any other. */
template <typename T>
struct TParameterValue
{
	using FType = std::decay_t<T>;
};

template <typename T>
struct TParameterValue<const T*>
{
	using FType = T*;
};

template <typename T>
using TParameterValueType = typename TParameterValue<T>::FType;

template <typename T>
struct TMemberFunctionTraits;

template <typename TClass, typename TResult, typename... TArguments>
struct TMemberFunctionTraits<TResult (TClass::*)(TArguments...)>
{
	using FClass = TClass;
	using FResult = std::decay_t<TResult>;
	using FArguments = std::tuple<TParameterValueType<TArguments>...>;

	/** What is given to the function has to come from somewhere, and what it changes of that would be lost. */
	static constexpr bool bHasValues =
		((bHasValue<TParameterValueType<TArguments>> &&
		  (!std::is_reference_v<TArguments> || std::is_const_v<std::remove_reference_t<TArguments>>)) &&
		 ...) &&
		(std::is_void_v<TResult> || bHasValue<FResult>);
};

template <typename TClass, typename TResult, typename... TArguments>
struct TMemberFunctionTraits<TResult (TClass::*)(TArguments...) const>
	: TMemberFunctionTraits<TResult (TClass::*)(TArguments...)>
{
};

/** What a parameter is when nothing is said, as its dynamic value: the C++ default, or what its type begins as. */
template <typename T>
FDynamicValue MakeParameterDefault(TParameterValueType<T> Value)
{
	return ReadMember<TParameterValueType<T>>(Value);
}

template <typename T>
FDynamicValue MakeParameterDefault()
{
	using FValue = TParameterValueType<T>;
	return ToMemberValue(MakeDefaultValue(MakeValueType<FValue>()), ReadMember<FValue>(FValue{}));
}

/** Calls an event that C++ declares and Blueprints define (BlueprintImplementableEvent). */
template <typename... TArguments>
void CallBlueprintEvent(UObject& Object, std::string_view Name, const TArguments&... Arguments)
{
	static_assert(
		(bHasValue<TArguments> && ...),
		"A UFUNCTION for Blueprints cannot have a parameter of this type: see UPROPERTY for those that can be");
	if (IBlueprintInstance* const Blueprint = Object.GetBlueprint())
	{
		const std::array<FDynamicValue, sizeof...(TArguments)> Values = {
			ToTypedValue(ReadMember<TArguments>(Arguments))...};
		Blueprint->CallEvent(Name, Values);
	}
}
} // namespace PPClassPrivate

/** A parameter of a UFUNCTION as the header tool found it. */
struct FParameterDesc
{
	std::string Name;
	FDynamicValue Default;
};

/** Describes one function for a UClass, with as many Parameters as it has. */
template <auto Function>
FClassFunction MakeClassFunction(std::string Name,
								 std::string Description,
								 EClassFunctionFlags Flags,
								 std::vector<FParameterDesc> Parameters)
{
	using FTraits = PPClassPrivate::TMemberFunctionTraits<decltype(Function)>;
	static_assert(FTraits::bHasValues,
				  "A UFUNCTION for Blueprints cannot have these parameters, or return this: both can have the types of "
				  "a UPROPERTY, by value or as const references, but for pointers to components and lists");
	FClassFunction Result;
	Result.Name = std::move(Name);
	Result.Description = std::move(Description);
	Result.Flags = Flags;
	if constexpr (FTraits::bHasValues)
	{
		using FArguments = typename FTraits::FArguments;
		[&]<size_t... Indices>(std::index_sequence<Indices...>)
		{
			(Result.Parameters.push_back({std::move(Parameters[Indices].Name),
										  MakeValueType<std::tuple_element_t<Indices, FArguments>>(),
										  std::move(Parameters[Indices].Default)}),
			 ...);
		}(std::make_index_sequence<std::tuple_size_v<FArguments>>{});
		if constexpr (!std::is_void_v<typename FTraits::FResult>)
		{
			Result.Result = MakeValueType<typename FTraits::FResult>();
		}
		Result.Call =
			[](UObject& Object, std::span<const FDynamicValue> Values, UWorld& World, FDynamicValue* OutResult) -> bool
		{
			FArguments Arguments{};
			const bool bFits = Values.size() == std::tuple_size_v<FArguments> &&
							   [&]<size_t... Indices>(std::index_sequence<Indices...>)
			{
				[[maybe_unused]] const FPropertyContext Context{&World, &World.GetClasses()};
				return (PPClassPrivate::WriteMember(std::get<Indices>(Arguments), Values[Indices], Context) && ...);
			}(std::make_index_sequence<std::tuple_size_v<FArguments>>{});
			if (!bFits)
			{
				return false;
			}
			const auto Invoke = [&Object](const auto&... Each) -> decltype(auto)
			{ return (static_cast<typename FTraits::FClass&>(Object).*Function)(Each...); };
			if constexpr (std::is_void_v<typename FTraits::FResult>)
			{
				(void)OutResult;
				std::apply(Invoke, Arguments);
			}
			else
			{
				const typename FTraits::FResult Returned = std::apply(Invoke, Arguments);
				if (OutResult != nullptr)
				{
					*OutResult = PPClassPrivate::ReadMember<typename FTraits::FResult>(Returned);
				}
			}
			return true;
		};
	}
	return Result;
}

/** How objects of class T are made, for Blueprints that derive from it too; null if no constructor can be called. */
template <typename T, bool bAbstract>
UClass::FCreateFunction GetCreateFunction()
{
	if constexpr (std::is_abstract_v<T> || (bAbstract && !std::is_default_constructible_v<T>))
	{
		return nullptr;
	}
	else
	{
		static_assert(std::is_default_constructible_v<T>, "A UCLASS needs a public constructor without parameters");
		return []() -> std::unique_ptr<UObject> { return std::make_unique<T>(); };
	}
}
