#include "Core/TypeIds.h"

#include "Core/Assert.h"
#include "Core/Registry.h"

#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
/**
 * What names a type in every image of the process. The name of its type_info does, unless the type is in an anonymous
 * namespace or a function: names of those can repeat from file to file. They belong to one image anyway, so the address
 * of their type_info tells them apart. Compilers write such names with `quotes' (MSVC), or with _GLOBAL__N_ and Z
 * (the others); a type that only has a Z in its name is told apart by its address needlessly, which does no harm.
 */
std::string GetTypeKey(const std::type_info& Type)
{
	std::string Key = Type.name();
	if (Key.find_first_of("`Z") != std::string::npos || Key.find("_GLOBAL__N_") != std::string::npos)
	{
		char Address[32];
		std::snprintf(Address, sizeof(Address), "@%p", static_cast<const void*>(&Type));
		Key += Address;
	}
	return Key;
}

class FTypeIdTable final : public ITypeIdTable
{
public:
	uint32 GetComponentTypeId(const std::type_info& Type, FMakeComponentPool MakePool, const void* Image) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		const auto [Found, bAdded] =
			Components.emplace(GetTypeKey(Type), FOwnedId{static_cast<uint32>(Pools.size()), Image});
		if (bAdded)
		{
			Pools.push_back({MakePool, Image});
		}
		return Found->second.Id;
	}

	std::unique_ptr<IComponentPool> MakeComponentPool(uint32 TypeId) override
	{
		FMakeComponentPool MakePool = nullptr;
		{
			std::lock_guard<std::mutex> Lock(Mutex);
			MakePool = TypeId < Pools.size() ? Pools[TypeId].MakePool : nullptr;
		}
		PP_CHECKF(MakePool != nullptr, "No such component type (its game module may be unloaded)");
		return MakePool();
	}

	const void* GetComponentTypeImage(uint32 TypeId) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		return TypeId < Pools.size() ? Pools[TypeId].Image : nullptr;
	}

	uint32 GetReflectedTypeId(const std::type_info& Type, const void* Image) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		const auto [Found, bAdded] = Reflected.emplace(GetTypeKey(Type), FOwnedId{NumReflected, Image});
		NumReflected += bAdded ? 1u : 0u;
		return Found->second.Id;
	}

	void ForgetImage(const void* Image) override
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		for (const auto& [Key, Owned] : Components)
		{
			if (Owned.Image == Image)
			{
				Pools[Owned.Id] = {};
			}
		}
		const auto IsOfImage = [Image](const auto& Entry) { return Entry.second.Image == Image; };
		std::erase_if(Components, IsOfImage);
		std::erase_if(Reflected, IsOfImage);
	}

	bool IsEmpty()
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		return Components.empty() && Reflected.empty();
	}

private:
	struct FOwnedId
	{
		uint32 Id = 0;
		const void* Image = nullptr;
	};

	struct FPoolSource
	{
		FMakeComponentPool MakePool = nullptr;
		const void* Image = nullptr;
	};

	std::mutex Mutex;
	std::unordered_map<std::string, FOwnedId> Components;
	std::unordered_map<std::string, FOwnedId> Reflected;
	/** By component type id; empty once the type's image is gone. */
	std::vector<FPoolSource> Pools;
	uint32 NumReflected = 0;
};

/** This image's own table. A function's static, because the initialisers of other files may already ask for ids. */
FTypeIdTable& GetOwnTable()
{
	static FTypeIdTable Table;
	return Table;
}

ITypeIdTable* GSharedTable = nullptr;
} // namespace

uint32 FTypeIds::GetComponentTypeId(const std::type_info& Type, FMakeComponentPool MakePool)
{
	return GetTable().GetComponentTypeId(Type, MakePool, GetImage());
}

std::unique_ptr<IComponentPool> FTypeIds::MakeComponentPool(uint32 TypeId)
{
	return GetTable().MakeComponentPool(TypeId);
}

uint32 FTypeIds::GetReflectedTypeId(const std::type_info& Type)
{
	return GetTable().GetReflectedTypeId(Type, GetImage());
}

ITypeIdTable& FTypeIds::GetTable()
{
	return GSharedTable != nullptr ? *GSharedTable : GetOwnTable();
}

void FTypeIds::SetTable(ITypeIdTable& Table)
{
	PP_CHECKF(GetOwnTable().IsEmpty(), "Type ids were given out before this image got the table of the process");
	GSharedTable = &Table;
}

const void* FTypeIds::GetImage()
{
	return &GSharedTable;
}
