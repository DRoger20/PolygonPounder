#pragma once

#include "Core/Assert.h"
#include "Core/Scene.h"

/**
 * One component of one entity, such as an actor's RigidBody. Unlike a pointer to it, which is only good until another
 * entity gets or loses a component of the type, it can be kept: it finds the component whenever it is used. It is false
 * while the entity has no such component, or is gone.
 */
template <typename T>
class TComponentRef
{
public:
	TComponentRef() = default;
	TComponentRef(FScene& InScene, FEntity InEntity) : Scene(&InScene), Entity(InEntity) {}

	T* Get() const { return Scene != nullptr ? Scene->GetRegistry().FindComponent<T>(Entity) : nullptr; }

	explicit operator bool() const { return Get() != nullptr; }

	/** The entity that has it, or had it. */
	FEntity GetEntity() const { return Entity; }

	T* operator->() const { return &**this; }

	T& operator*() const
	{
		T* Component = Get();
		PP_CHECKF(Component != nullptr, "The entity does not have the component");
		return *Component;
	}

private:
	FScene* Scene = nullptr;
	FEntity Entity = NullEntity;
};
