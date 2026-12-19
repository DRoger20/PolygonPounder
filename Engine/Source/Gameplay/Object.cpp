#include "Gameplay/Object.h"

#include "Core/Assert.h"

#include <utility>

UClass::UClass(std::string InName,
			   std::string InDescription,
			   std::string InHeader,
			   const UClass* InSuper,
			   FCreateFunction InCreate,
			   EClassPlacement InPlacement,
			   std::vector<FClassProperty> InProperties)
	: Name(std::move(InName)), Description(std::move(InDescription)), Header(std::move(InHeader)), Super(InSuper),
	  Create(InCreate), bPlaceable(InPlacement == EClassPlacement::Inherit ? (Super == nullptr || Super->bPlaceable)
																		   : InPlacement == EClassPlacement::Placeable),
	  Properties(std::move(InProperties))
{
}

UClass::~UClass() = default;

bool UClass::IsChildOf(const UClass* Base) const
{
	if (Base == nullptr)
	{
		return false;
	}
	for (const UClass* Class = this; Class != nullptr; Class = Class->Super)
	{
		if (Class == Base || Class->Name == Base->Name)
		{
			return true;
		}
	}
	return false;
}

std::vector<const FClassProperty*> UClass::GetProperties() const
{
	std::vector<const FClassProperty*> All = Super != nullptr ? Super->GetProperties() : decltype(All)();
	for (const FClassProperty& Property : Properties)
	{
		All.push_back(&Property);
	}
	return All;
}

const FClassProperty* UClass::FindProperty(std::string_view PropertyName) const
{
	for (const UClass* Class = this; Class != nullptr; Class = Class->Super)
	{
		for (const FClassProperty& Property : Class->Properties)
		{
			if (Property.Name == PropertyName)
			{
				return &Property;
			}
		}
	}
	return nullptr;
}

std::unique_ptr<UObject> UClass::CreateObject() const
{
	PP_CHECKF(Create != nullptr, "Abstract classes cannot be created");
	std::unique_ptr<UObject> Object = Create();
	Object->Class = this;
	return Object;
}

const UObject& UClass::GetDefaultObject() const
{
	if (!DefaultObject)
	{
		DefaultObject = CreateObject();
	}
	return *DefaultObject;
}

const UClass* UObject::StaticClass()
{
	static const UClass Class(
		"Object", "The base of gameplay classes", "Gameplay/Object.h", nullptr, nullptr, EClassPlacement::Inherit, {});
	return &Class;
}
