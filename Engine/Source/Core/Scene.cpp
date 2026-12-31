#include "Core/Scene.h"

#include <algorithm>
#include <unordered_set>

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

	return ToWorld(Entity, Transform->GetLocalMatrix());
}

glm::mat4 FScene::GetParentMatrix(FEntity Entity) const
{
	return ToWorld(Entity, glm::mat4(1.0f));
}

glm::mat4 FScene::ToWorld(FEntity Entity, glm::mat4 Matrix) const
{
	while (!Entity.IsNull())
	{
		const FTransformSpace Space = GetTransformSpace(Entity);
		if (Space.Bone != nullptr)
		{
			Matrix = *Space.Bone * Matrix;
		}
		if (const FTransformComponent* Transform = Registry.FindComponent<FTransformComponent>(Space.Entity))
		{
			Matrix = Transform->GetLocalMatrix() * Matrix;
		}
		Entity = Space.Entity;
	}
	return Matrix;
}

FTransformSpace FScene::GetTransformSpace(FEntity Entity) const
{
	const FEntity Parent = GetParent(Entity);
	const FBoneAttachmentComponent* Attachment = Registry.FindComponent<FBoneAttachmentComponent>(Entity);
	if (Attachment == nullptr)
	{
		return {Parent, nullptr};
	}
	const FEntity Player = FindAnimationPlayer(Parent);
	const glm::mat4* Bone =
		Player.IsNull() ? nullptr
						: Registry.GetComponent<FAnimationPlayerComponent>(Player).Pose.FindBone(Attachment->Bone);
	return Bone != nullptr ? FTransformSpace{Player, Bone} : FTransformSpace{Parent, nullptr};
}

FEntity FScene::FindAnimationPlayer(FEntity Entity) const
{
	while (!Entity.IsNull() && !Registry.HasComponent<FAnimationPlayerComponent>(Entity))
	{
		Entity = GetParent(Entity);
	}
	return Entity;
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

std::vector<FEntity> FScene::GetRoots() const
{
	std::vector<FEntity> Roots;
	Registry.ForEach<FHierarchyComponent>(
		[&Roots](FEntity Entity, const FHierarchyComponent& Hierarchy)
		{
			if (Hierarchy.Parent.IsNull())
			{
				Roots.push_back(Entity);
			}
		});
	// Entity indices follow creation order.
	std::sort(Roots.begin(), Roots.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	return Roots;
}

std::vector<FEntity> FScene::GetTopmost(std::span<const FEntity> Entities) const
{
	const std::unordered_set<FEntity> Listed(Entities.begin(), Entities.end());
	std::unordered_set<FEntity> Taken;
	std::vector<FEntity> Topmost;
	for (FEntity Entity : Entities)
	{
		if (!Registry.HasComponent<FHierarchyComponent>(Entity))
		{
			continue;
		}
		FEntity Above = GetParent(Entity);
		while (!Above.IsNull() && !Listed.contains(Above))
		{
			Above = GetParent(Above);
		}
		if (Above.IsNull() && Taken.insert(Entity).second)
		{
			Topmost.push_back(Entity);
		}
	}
	return Topmost;
}

std::vector<FEntity> FScene::GetSubtrees(std::span<const FEntity> Entities) const
{
	std::vector<FEntity> Ordered;
	std::unordered_set<FEntity> Visited;
	std::vector<FEntity> Stack;
	for (FEntity Root : Entities)
	{
		if (!Registry.HasComponent<FHierarchyComponent>(Root))
		{
			continue;
		}
		Stack.push_back(Root);
		while (!Stack.empty())
		{
			const FEntity Entity = Stack.back();
			Stack.pop_back();
			if (!Visited.insert(Entity).second)
			{
				continue;
			}
			Ordered.push_back(Entity);
			const std::vector<FEntity>& Children = GetChildren(Entity);
			Stack.insert(Stack.end(), Children.rbegin(), Children.rend());
		}
	}
	return Ordered;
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
