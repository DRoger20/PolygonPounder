#include "Core/Registry.h"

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
		Generations.push_back(0);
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
