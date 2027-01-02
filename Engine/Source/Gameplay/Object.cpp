#include "Gameplay/Object.h"

#include "Core/Assert.h"

#include <utility>

UClass::UClass(std::string InName,
			   std::string InDescription,
			   std::string InHeader,
			   const UClass* InSuper,
			   FCreateFunction InCreate,
			   bool bInAbstract,
			   EClassPlacement InPlacement,
			   std::vector<FClassProperty> InProperties,
			   std::vector<FClassFunction> InFunctions)
	: Name(std::move(InName)), Description(std::move(InDescription)), Header(std::move(InHeader)), Super(InSuper),
	  Create(InCreate), bAbstract(bInAbstract || InCreate == nullptr),
	  bPlaceable(InPlacement == EClassPlacement::Inherit ? (Super == nullptr || Super->bPlaceable)
														 : InPlacement == EClassPlacement::Placeable),
	  Properties(std::move(InProperties)), Functions(std::move(InFunctions))
{
}

UClass::UClass(std::string InName,
			   std::string InDescription,
			   std::string InFile,
			   const UClass& InSuper,
			   const IBlueprintClass& InBlueprint,
			   std::vector<FClassProperty> InProperties,
			   std::vector<FClassFunction> InFunctions)
	: Name(std::move(InName)), Description(std::move(InDescription)), Header(std::move(InFile)), Super(&InSuper),
	  Create(InSuper.Create), Blueprint(&InBlueprint), bAbstract(false), bPlaceable(InSuper.bPlaceable),
	  Properties(std::move(InProperties)), Functions(std::move(InFunctions))
{
	PP_CHECKF(Create != nullptr, "No Blueprint can derive from a class that cannot be made");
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

std::vector<const FClassFunction*> UClass::GetFunctions() const
{
	std::vector<const FClassFunction*> All = Super != nullptr ? Super->GetFunctions() : decltype(All)();
	for (const FClassFunction& Function : Functions)
	{
		All.push_back(&Function);
	}
	return All;
}

const FClassFunction* UClass::FindFunction(std::string_view FunctionName) const
{
	for (const UClass* Class = this; Class != nullptr; Class = Class->Super)
	{
		for (const FClassFunction& Function : Class->Functions)
		{
			if (Function.Name == FunctionName)
			{
				return &Function;
			}
		}
	}
	return nullptr;
}

std::unique_ptr<UObject> UClass::CreateObject() const
{
	PP_CHECKF(!bAbstract, "Abstract classes cannot be created");
	return MakeObject();
}

std::unique_ptr<UObject> UClass::MakeObject() const
{
	PP_CHECKF(Create != nullptr, "A class without a constructor that can be called makes no objects");
	std::unique_ptr<UObject> Object = Create();
	Object->Class = this;
	if (Blueprint != nullptr)
	{
		Object->Blueprint = Blueprint->MakeInstance(*Object);
		Blueprint->ApplyDefaults(*Object);
	}
	return Object;
}

const UObject& UClass::GetDefaultObject() const
{
	if (!DefaultObject)
	{
		DefaultObject = MakeObject();
	}
	return *DefaultObject;
}

const UClass* UObject::StaticClass()
{
	static const UClass Class("Object",
							  "The base of gameplay classes",
							  "Gameplay/Object.h",
							  nullptr,
							  nullptr,
							  true,
							  EClassPlacement::Inherit,
							  {},
							  {});
	return &Class;
}
