#include "Gameplay/ClassRegistry.h"

#include "Core/Log.h"
#include "Gameplay/Actor.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/Object.h"

#include <algorithm>

// Written by the header tool from this folder's headers.
void GetGameplayClasses(std::vector<const UClass*>& OutClasses);

FClassRegistry::FClassRegistry()
{
	std::vector<const UClass*> EngineClasses;
	GetGameplayClasses(EngineClasses);
	for (const UClass* Class : EngineClasses)
	{
		Add(Class);
	}
}

bool FClassRegistry::Add(const UClass* Class)
{
	const auto Place =
		std::lower_bound(Classes.begin(),
						 Classes.end(),
						 Class->GetName(),
						 [](const UClass* Candidate, const std::string& Name) { return Candidate->GetName() < Name; });
	if (Place != Classes.end() && (*Place)->GetName() == Class->GetName())
	{
		PP_LOG(Gameplay, Error, "There is a C++ class called %s already: rename one", Class->GetName().c_str());
		return false;
	}
	Classes.insert(Place, Class);
	return true;
}

void FClassRegistry::Remove(const UClass* Class)
{
	std::erase(Classes, Class);
}

const UClass* FClassRegistry::Find(std::string_view Name) const
{
	const auto Place = std::lower_bound(Classes.begin(),
										Classes.end(),
										Name,
										[](const UClass* Candidate, std::string_view Wanted)
										{ return Candidate->GetName() < Wanted; });
	return Place != Classes.end() && (*Place)->GetName() == Name ? *Place : nullptr;
}

std::vector<std::string> FClassRegistry::GetNamesOf(const UClass* Base) const
{
	std::vector<std::string> Names;
	for (const UClass* Class : Classes)
	{
		if (!Class->IsAbstract() && Class->IsChildOf(Base))
		{
			Names.push_back(Class->GetName());
		}
	}
	return Names;
}

std::vector<std::string> FClassRegistry::GetPlaceableClasses() const
{
	std::vector<std::string> Names;
	for (const UClass* Class : Classes)
	{
		if (Class->IsPlaceable())
		{
			Names.push_back(Class->GetName());
		}
	}
	return Names;
}

std::optional<std::vector<FScriptField>> FClassRegistry::Describe(std::string_view Name) const
{
	const UClass* Class = Find(Name);
	if (Class == nullptr || Class->IsAbstract())
	{
		return std::nullopt;
	}
	std::vector<FScriptField> Fields;
	for (const FClassProperty* Property : Class->GetProperties())
	{
		if (Property->HasFlag(EClassPropertyFlags::Edit) && Property->Get != nullptr)
		{
			Fields.push_back({Property->Name, Property->Get(Class->GetDefaultObject())});
		}
	}
	return Fields;
}
