#include "Core/Registry.h"

#include <algorithm>

FEntity FRegistry::CreateEntity()
{
	uint32 Index;
	if (!FreeIndices.empty())
	{
		Index = FreeIndices.back();
		FreeIndices.pop_back();
	}
	else
	{
		Index = static_cast<uint32>(Generations.size());
		PP_CHECKF(Index != FEntity::InvalidIndex, "Entity index space exhausted");
		Generations.push_back(FirstGeneration);
	}
	++NumAlive;
	return FEntity{Index, Generations[Index]};
}

void FRegistry::DestroyEntity(FEntity Entity)
{
	PP_CHECKF(IsValid(Entity), "DestroyEntity called with an invalid entity");

	for (const std::unique_ptr<IComponentPool>& Pool : Pools)
	{
		if (Pool)
		{
			Pool->Remove(Entity);
		}
	}

	++Generations[Entity.Index];
	FreeIndices.push_back(Entity.Index);
	--NumAlive;
}

void FRegistry::InvalidateHandlesOf(const FRegistry& Previous)
{
	PP_CHECKF(Generations.empty(), "InvalidateHandlesOf called on a registry that had entities");
	FirstGeneration = Previous.FirstGeneration;
	for (const uint32 Generation : Previous.Generations)
	{
		FirstGeneration = std::max(FirstGeneration, Generation + 1);
	}
}

void FRegistry::RemoveForeignComponents()
{
	for (size_t TypeId = 0; TypeId < Pools.size(); ++TypeId)
	{
		if (Pools[TypeId] &&
			FTypeIds::GetTable().GetComponentTypeImage(static_cast<uint32>(TypeId)) != FTypeIds::GetImage())
		{
			Pools[TypeId].reset();
		}
	}
}

bool FRegistry::IsValid(FEntity Entity) const
{
	return !Entity.IsNull() && Entity.Index < Generations.size() && Generations[Entity.Index] == Entity.Generation;
}
