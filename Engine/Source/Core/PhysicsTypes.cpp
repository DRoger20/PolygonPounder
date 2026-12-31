#include "Core/PhysicsTypes.h"

#include "Core/Scene.h"

bool HasBodyAbove(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	for (FEntity Above = Scene.GetParent(Entity); !Above.IsNull(); Above = Scene.GetParent(Above))
	{
		if (Registry.HasComponent<FRigidBodyComponent>(Above) || Registry.HasComponent<FCharacterComponent>(Above))
		{
			return true;
		}
	}
	return false;
}

bool IsStaticCollider(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const FColliderComponent* Collider = Registry.FindComponent<FColliderComponent>(Entity);
	if (Collider == nullptr || Collider->bIsTrigger || Registry.HasComponent<FCharacterComponent>(Entity))
	{
		return false;
	}
	const FRigidBodyComponent* Body = Registry.FindComponent<FRigidBodyComponent>(Entity);
	return Body != nullptr ? Body->Type == EBodyType::Static : !HasBodyAbove(Scene, Entity);
}
