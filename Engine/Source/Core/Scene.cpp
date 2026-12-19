#include "Core/Scene.h"

#include <algorithm>

FEntity FScene::CreateEntity(std::string Name)
{
	const FEntity Entity = Registry.CreateEntity();
	Registry.AddComponent<FNameComponent>(Entity, FNameComponent{std::move(Name)});
	Registry.AddComponent<FTransformComponent>(Entity);
	Registry.AddComponent<FHierarchyComponent>(Entity);
	return Entity;
}

void FScene::DestroyEntity(FEntity Entity)
{
	PP_CHECKF(Registry.IsValid(Entity), "DestroyEntity called with an invalid entity");

	// Copy: destroying a child mutates this entity's child list through SetParent bookkeeping.
	const std::vector<FEntity> Children = GetChildren(Entity);
	for (const FEntity Child : Children)
	{
		DestroyEntity(Child);
	}

	SetParent(Entity, NullEntity);
	Registry.DestroyEntity(Entity);
}

bool FScene::SetParent(FEntity Child, FEntity NewParent)
{
	if (!Registry.IsValid(Child) || (!NewParent.IsNull() && !Registry.IsValid(NewParent)))
	{
		return false;
	}
	if (Child == NewParent || (!NewParent.IsNull() && IsAncestorOf(Child, NewParent)))
	{
		return false;
	}

	FHierarchyComponent& ChildHierarchy = Registry.GetComponent<FHierarchyComponent>(Child);
	if (ChildHierarchy.Parent == NewParent)
	{
		return true;
	}

	if (!ChildHierarchy.Parent.IsNull())
	{
		std::vector<FEntity>& OldSiblings = Registry.GetComponent<FHierarchyComponent>(ChildHierarchy.Parent).Children;
		OldSiblings.erase(std::remove(OldSiblings.begin(), OldSiblings.end(), Child), OldSiblings.end());
	}

	ChildHierarchy.Parent = NewParent;
	if (!NewParent.IsNull())
	{
		Registry.GetComponent<FHierarchyComponent>(NewParent).Children.push_back(Child);
	}
	return true;
}

FEntity FScene::GetParent(FEntity Entity) const
{
	const FHierarchyComponent* Hierarchy = Registry.FindComponent<FHierarchyComponent>(Entity);
	return Hierarchy != nullptr ? Hierarchy->Parent : NullEntity;
}

const std::vector<FEntity>& FScene::GetChildren(FEntity Entity) const
{
	static const std::vector<FEntity> Empty;
	const FHierarchyComponent* Hierarchy = Registry.FindComponent<FHierarchyComponent>(Entity);
	return Hierarchy != nullptr ? Hierarchy->Children : Empty;
}

bool FScene::IsAncestorOf(FEntity Ancestor, FEntity Entity) const
{
	for (FEntity Current = GetParent(Entity); !Current.IsNull(); Current = GetParent(Current))
	{
		if (Current == Ancestor)
		{
			return true;
		}
	}
	return false;
}

glm::mat4 FScene::GetWorldMatrix(FEntity Entity) const
{
	const FTransformComponent* Transform = Registry.FindComponent<FTransformComponent>(Entity);
	if (Transform == nullptr)
	{
		return glm::mat4(1.0f);
	}

	glm::mat4 World = Transform->GetLocalMatrix();
	for (FEntity Parent = GetParent(Entity); !Parent.IsNull(); Parent = GetParent(Parent))
	{
		if (const FTransformComponent* ParentTransform = Registry.FindComponent<FTransformComponent>(Parent))
		{
			World = ParentTransform->GetLocalMatrix() * World;
		}
	}
	return World;
}

FEntity FScene::FindViewCamera() const
{
	if (Registry.IsValid(ActiveCamera) && Registry.HasComponent<FCameraComponent>(ActiveCamera))
	{
		return ActiveCamera;
	}
	FEntity First = NullEntity;
	Registry.ForEach<FCameraComponent>(
		[&First](FEntity Entity, const FCameraComponent&)
		{
			if (First.IsNull())
			{
				First = Entity;
			}
		});
	return First;
}

std::optional<FCameraView> FScene::GetCameraView() const
{
	const FEntity Camera = FindViewCamera();
	if (Camera.IsNull())
	{
		return std::nullopt;
	}
	return FCameraView{GetWorldMatrix(Camera), Registry.GetComponent<FCameraComponent>(Camera)};
}

FEntity FScene::FindEntityByName(std::string_view Name) const
{
	FEntity Result = NullEntity;
	Registry.ForEach<FNameComponent>(
		[&](FEntity Entity, const FNameComponent& NameComponent)
		{
			if (Result.IsNull() && NameComponent.Name == Name)
			{
				Result = Entity;
			}
		});
	return Result;
}
