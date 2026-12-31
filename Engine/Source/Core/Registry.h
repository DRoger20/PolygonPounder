#pragma once

#include "Core/Assert.h"
#include "Core/CoreTypes.h"
#include "Core/Entity.h"
#include "Core/TypeIds.h"

#include <memory>
#include <tuple>
#include <utility>
#include <vector>

/** Type erased interface so the registry can clean up components when an entity is destroyed. */
class IComponentPool
{
public:
	virtual ~IComponentPool() = default;
	virtual void Remove(FEntity Entity) = 0;
};

/** Sparse set storage: O(1) add/remove/lookup and densely packed components for fast iteration. */
template <typename T>
class TComponentPool final : public IComponentPool
{
public:
	bool Contains(FEntity Entity) const
	{
		if (Entity.IsNull() || Entity.Index >= Sparse.size())
		{
			return false;
		}
		const uint32 DenseIndex = Sparse[Entity.Index];
		return DenseIndex != FEntity::InvalidIndex && Entities[DenseIndex] == Entity;
	}

	template <typename... TArgs>
	T& Emplace(FEntity Entity, TArgs&&... Args)
	{
		PP_CHECKF(!Entity.IsNull(), "Cannot add a component to the null entity");
		PP_CHECKF(!Contains(Entity), "Entity already has this component");

		if (Entity.Index >= Sparse.size())
		{
			Sparse.resize(static_cast<size_t>(Entity.Index) + 1, FEntity::InvalidIndex);
		}
		Sparse[Entity.Index] = static_cast<uint32>(Entities.size());
		Entities.push_back(Entity);
		return Components.emplace_back(std::forward<TArgs>(Args)...);
	}

	void Remove(FEntity Entity) override
	{
		if (!Contains(Entity))
		{
			return;
		}
		const uint32 DenseIndex = Sparse[Entity.Index];
		const uint32 LastIndex = static_cast<uint32>(Entities.size() - 1);

		if (DenseIndex != LastIndex)
		{
			Entities[DenseIndex] = Entities[LastIndex];
			Components[DenseIndex] = std::move(Components[LastIndex]);
			Sparse[Entities[DenseIndex].Index] = DenseIndex;
		}
		Entities.pop_back();
		Components.pop_back();
		Sparse[Entity.Index] = FEntity::InvalidIndex;
	}

	T* Find(FEntity Entity) { return Contains(Entity) ? &Components[Sparse[Entity.Index]] : nullptr; }

	const T* Find(FEntity Entity) const { return Contains(Entity) ? &Components[Sparse[Entity.Index]] : nullptr; }

	uint32 Num() const { return static_cast<uint32>(Entities.size()); }

	FEntity GetEntityAt(uint32 DenseIndex) const { return Entities[DenseIndex]; }

	T& GetComponentAt(uint32 DenseIndex) { return Components[DenseIndex]; }

	const T& GetComponentAt(uint32 DenseIndex) const { return Components[DenseIndex]; }

private:
	std::vector<uint32> Sparse;
	std::vector<FEntity> Entities;
	std::vector<T> Components;
};

/** The id of a component type: the same in the whole process, game modules included (see ITypeIdTable). */
template <typename T>
uint32 GetComponentTypeId()
{
	static const uint32 TypeId = FTypeIds::GetComponentTypeId(
		typeid(T), []() -> std::unique_ptr<IComponentPool> { return std::make_unique<TComponentPool<T>>(); });
	return TypeId;
}

/**
 * Owns entities and their components.
 *
 * Iteration rules for ForEach: the visited component may be removed, and the visited entity may be destroyed,
 * from inside the callback. Adding components of the iterated types from inside the callback is not supported.
 */
class FRegistry
{
public:
	FEntity CreateEntity();

	/** Destroys the entity and all of its components. The handle becomes invalid. */
	void DestroyEntity(FEntity Entity);

	bool IsValid(FEntity Entity) const;

	/**
	 * Makes sure that no handle to an entity Previous ever had is valid here: for the registry of a scene that plays in
	 * place of another, since the game's code may have kept some. Only before this one has entities (checked).
	 */
	void InvalidateHandlesOf(const FRegistry& Previous);

	/** Number of live entities. */
	uint32 Num() const { return NumAlive; }

	template <typename T, typename... TArgs>
	T& AddComponent(FEntity Entity, TArgs&&... Args)
	{
		PP_CHECKF(IsValid(Entity), "AddComponent called with an invalid entity");
		return GetOrCreatePool<T>().Emplace(Entity, std::forward<TArgs>(Args)...);
	}

	template <typename T>
	bool HasComponent(FEntity Entity) const
	{
		const TComponentPool<T>* Pool = FindPool<T>();
		return Pool != nullptr && Pool->Contains(Entity);
	}

	template <typename T>
	T& GetComponent(FEntity Entity)
	{
		T* Component = FindComponent<T>(Entity);
		PP_CHECKF(Component != nullptr, "Entity does not have the requested component");
		return *Component;
	}

	template <typename T>
	const T& GetComponent(FEntity Entity) const
	{
		const T* Component = FindComponent<T>(Entity);
		PP_CHECKF(Component != nullptr, "Entity does not have the requested component");
		return *Component;
	}

	template <typename T>
	T* FindComponent(FEntity Entity)
	{
		TComponentPool<T>* Pool = FindPool<T>();
		return Pool != nullptr ? Pool->Find(Entity) : nullptr;
	}

	template <typename T>
	const T* FindComponent(FEntity Entity) const
	{
		const TComponentPool<T>* Pool = FindPool<T>();
		return Pool != nullptr ? Pool->Find(Entity) : nullptr;
	}

	template <typename T>
	void RemoveComponent(FEntity Entity)
	{
		if (TComponentPool<T>* Pool = FindPool<T>())
		{
			Pool->Remove(Entity);
		}
	}

	/**
	 * Removes every component whose type another image of the process brought (see ITypeIdTable), such as those only a
	 * game module knows: before the module is unloaded, as their code goes with it.
	 */
	void RemoveForeignComponents();

	/** Invokes Func(FEntity, T0&, T1&, ...) for every entity that has all of the listed components. */
	template <typename... TComponents, typename TFunc>
	void ForEach(TFunc&& Func)
	{
		static_assert(sizeof...(TComponents) > 0, "ForEach needs at least one component type");
		using FFirst = std::tuple_element_t<0, std::tuple<TComponents...>>;

		TComponentPool<FFirst>* Pool = FindPool<FFirst>();
		if (Pool == nullptr)
		{
			return;
		}

		// Iterate backwards so swap-remove of the current element during the callback is safe.
		for (uint32 Index = Pool->Num(); Index > 0; --Index)
		{
			const uint32 DenseIndex = Index - 1;
			if (DenseIndex >= Pool->Num())
			{
				continue;
			}
			const FEntity Entity = Pool->GetEntityAt(DenseIndex);
			if ((HasComponent<TComponents>(Entity) && ...))
			{
				Func(Entity, GetComponent<TComponents>(Entity)...);
			}
		}
	}

	/** Read-only variant of ForEach: Func(FEntity, const T0&, const T1&, ...). */
	template <typename... TComponents, typename TFunc>
	void ForEach(TFunc&& Func) const
	{
		static_assert(sizeof...(TComponents) > 0, "ForEach needs at least one component type");
		using FFirst = std::tuple_element_t<0, std::tuple<TComponents...>>;

		const TComponentPool<FFirst>* Pool = FindPool<FFirst>();
		if (Pool == nullptr)
		{
			return;
		}

		for (uint32 DenseIndex = 0; DenseIndex < Pool->Num(); ++DenseIndex)
		{
			const FEntity Entity = Pool->GetEntityAt(DenseIndex);
			if ((HasComponent<TComponents>(Entity) && ...))
			{
				Func(Entity, *FindComponent<TComponents>(Entity)...);
			}
		}
	}

private:
	template <typename T>
	TComponentPool<T>* FindPool()
	{
		const uint32 TypeId = GetComponentTypeId<T>();
		return TypeId < Pools.size() ? static_cast<TComponentPool<T>*>(Pools[TypeId].get()) : nullptr;
	}

	template <typename T>
	const TComponentPool<T>* FindPool() const
	{
		const uint32 TypeId = GetComponentTypeId<T>();
		return TypeId < Pools.size() ? static_cast<const TComponentPool<T>*>(Pools[TypeId].get()) : nullptr;
	}

	template <typename T>
	TComponentPool<T>& GetOrCreatePool()
	{
		const uint32 TypeId = GetComponentTypeId<T>();
		if (TypeId >= Pools.size())
		{
			Pools.resize(static_cast<size_t>(TypeId) + 1);
		}
		if (!Pools[TypeId])
		{
			Pools[TypeId] = FTypeIds::MakeComponentPool(TypeId);
		}
		return *static_cast<TComponentPool<T>*>(Pools[TypeId].get());
	}

	std::vector<std::unique_ptr<IComponentPool>> Pools;
	std::vector<uint32> Generations;
	/** What an index starts with when it is first used. */
	uint32 FirstGeneration = 0;
	std::vector<uint32> FreeIndices;
	uint32 NumAlive = 0;
};
