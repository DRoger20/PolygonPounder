#include "Core/PhysicsTypes.h"

#include "Core/Scene.h"

namespace
{
bool HasBodyComponent(const FRegistry& Registry, FEntity Entity)
{
	return Registry.HasComponent<FRigidBodyComponent>(Entity) || Registry.HasComponent<FCharacterComponent>(Entity);
}
} // namespace

FLandscapeId GetColliderLandscape(const FRegistry& Registry, FEntity Entity)
{
	const FColliderComponent* Collider = Registry.FindComponent<FColliderComponent>(Entity);
	const FLandscapeComponent* Landscape = Registry.FindComponent<FLandscapeComponent>(Entity);
	const FMeshRendererComponent* MeshRenderer = Registry.FindComponent<FMeshRendererComponent>(Entity);
	return Collider != nullptr && Landscape != nullptr && Collider->Shape == EColliderShape::Mesh &&
				   Collider->MeshId == InvalidMeshId &&
				   (MeshRenderer == nullptr || MeshRenderer->MeshId == InvalidMeshId)
			   ? Landscape->LandscapeId
			   : InvalidLandscapeId;
}

FEntity FindBodyAbove(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	FEntity Above = Scene.GetParent(Entity);
	while (!Above.IsNull() && !HasBodyComponent(Registry, Above))
	{
		Above = Scene.GetParent(Above);
	}
	return Above;
}

EColliderRole GetColliderRole(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	if (HasBodyComponent(Registry, Entity))
	{
		return EColliderRole::OwnBody;
	}
	const FEntity Above = FindBodyAbove(Scene, Entity);
	if (Above.IsNull())
	{
		return EColliderRole::OwnBody;
	}
	const FColliderComponent* Collider = Registry.FindComponent<FColliderComponent>(Entity);
	if (Collider != nullptr && Collider->bIsTrigger)
	{
		return EColliderRole::Follower;
	}
	// A bone moves all the time, which the shape of a body should not.
	for (FEntity Current = Entity; Current != Above; Current = Scene.GetParent(Current))
	{
		if (Registry.HasComponent<FBoneAttachmentComponent>(Current))
		{
			return EColliderRole::Follower;
		}
	}
	return EColliderRole::PartOfBody;
}

bool IsStaticCollider(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const FColliderComponent* Collider = Registry.FindComponent<FColliderComponent>(Entity);
	if (Collider == nullptr || Collider->bIsTrigger)
	{
		return false;
	}
	FEntity Owner = Entity;
	switch (GetColliderRole(Scene, Entity))
	{
		case EColliderRole::OwnBody:
			break;
		case EColliderRole::PartOfBody:
		{
			Owner = FindBodyAbove(Scene, Entity);
			// The parts of a trigger are triggers too.
			const FColliderComponent* Whole = Registry.FindComponent<FColliderComponent>(Owner);
			if (Whole != nullptr && Whole->bIsTrigger)
			{
				return false;
			}
			break;
		}
		case EColliderRole::Follower:
			return false;
	}
	const FRigidBodyComponent* Body = Registry.FindComponent<FRigidBodyComponent>(Owner);
	return !Registry.HasComponent<FCharacterComponent>(Owner) && (Body == nullptr || Body->Type == EBodyType::Static);
}
