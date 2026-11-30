#include "Editor/EditorSession.h"

#include "Core/Components.h"

FEditorSession::FEditorSession(const FTypeRegistry& InTypes, IAssetResolver* InAssets)
	: Types(InTypes), Assets(InAssets), Scene(std::make_unique<FScene>())
{
}

FEntity FEditorSession::GetSelection() const
{
	return Scene->GetRegistry().IsValid(Selection) ? Selection : NullEntity;
}

void FEditorSession::Select(FEntity Entity)
{
	Selection = Scene->GetRegistry().IsValid(Entity) ? Entity : NullEntity;
}

FEntity FEditorSession::CreateEntity(std::string Name, FEntity Parent)
{
	const FEntity Entity = Scene->CreateEntity(std::move(Name));
	if (Scene->GetRegistry().IsValid(Parent))
	{
		Scene->SetParent(Entity, Parent);
	}
	Select(Entity);
	bModified = true;
	return Entity;
}

void FEditorSession::DestroyEntity(FEntity Entity)
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		return;
	}
	const FEntity Selected = GetSelection();
	if (Selected == Entity || Scene->IsAncestorOf(Entity, Selected))
	{
		Selection = NullEntity;
	}
	Scene->DestroyEntity(Entity);
	bModified = true;
}

FEntity FEditorSession::DuplicateEntity(FEntity Entity)
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		return NullEntity;
	}
	// A prefab of the subtree, loaded again under the same parent: the serializer remaps references into the copy.
	const FSceneSerializer Serializer(Types, Assets);
	const FEntity Roots[] = {Entity};
	const FSceneLoadResult Result =
		Serializer.Load(*Scene, Serializer.SaveEntities(*Scene, Roots), Scene->GetParent(Entity));
	if (!Result.bSuccess || Result.Roots.empty())
	{
		return NullEntity;
	}
	Select(Result.Roots.front());
	bModified = true;
	return Result.Roots.front();
}

FEntity FEditorSession::InstantiatePrefab(const std::filesystem::path& File,
										  FEntity Parent,
										  std::string& OutError,
										  std::vector<std::string>& OutWarnings)
{
	const FSceneSerializer Serializer(Types, Assets);
	const FEntity Under = Scene->GetRegistry().IsValid(Parent) ? Parent : NullEntity;
	FSceneLoadResult Result = Serializer.LoadFromFile(*Scene, File, Under);
	OutWarnings = std::move(Result.Warnings);
	if (!Result.bSuccess)
	{
		OutError = std::move(Result.Error);
		return NullEntity;
	}
	bModified = true;
	if (Result.Roots.empty())
	{
		return NullEntity;
	}
	Select(Result.Roots.front());
	return Result.Roots.front();
}

bool FEditorSession::SetParent(FEntity Entity, FEntity NewParent)
{
	if (!Scene->SetParent(Entity, NewParent))
	{
		return false;
	}
	bModified = true;
	return true;
}

bool FEditorSession::SetWorldMatrix(FEntity Entity, const glm::mat4& World)
{
	FRegistry& Registry = Scene->GetRegistry();
	if (!Registry.IsValid(Entity))
	{
		return false;
	}
	const FEntity Parent = Scene->GetParent(Entity);
	const glm::mat4 Local = Parent.IsNull() ? World : glm::inverse(Scene->GetWorldMatrix(Parent)) * World;
	const std::optional<FTransformComponent> Transform = FTransformComponent::FromMatrix(Local);
	if (!Transform)
	{
		return false;
	}
	if (FTransformComponent* Existing = Registry.FindComponent<FTransformComponent>(Entity))
	{
		*Existing = *Transform;
	}
	else
	{
		Registry.AddComponent<FTransformComponent>(Entity, *Transform);
	}
	bModified = true;
	return true;
}

bool FEditorSession::RenameEntity(FEntity Entity, std::string Name)
{
	FRegistry& Registry = Scene->GetRegistry();
	if (!Registry.IsValid(Entity))
	{
		return false;
	}
	FNameComponent* NameComponent = Registry.FindComponent<FNameComponent>(Entity);
	if (NameComponent == nullptr)
	{
		NameComponent = &Registry.AddComponent<FNameComponent>(Entity);
	}
	NameComponent->Name = std::move(Name);
	bModified = true;
	return true;
}

bool FEditorSession::AddComponent(FEntity Entity, const FComponentTypeInfo& Type)
{
	FRegistry& Registry = Scene->GetRegistry();
	if (!Registry.IsValid(Entity))
	{
		return false;
	}
	if (!Type.Has(Registry, Entity))
	{
		Type.FindOrAdd(Registry, Entity);
		bModified = true;
	}
	return true;
}

bool FEditorSession::RemoveComponent(FEntity Entity, const FComponentTypeInfo& Type)
{
	FRegistry& Registry = Scene->GetRegistry();
	if (!Registry.IsValid(Entity) || Type.ComponentTypeId == GetComponentTypeId<FTransformComponent>())
	{
		return false;
	}
	if (Type.Has(Registry, Entity))
	{
		Type.Remove(Registry, Entity);
		bModified = true;
	}
	return true;
}

void FEditorSession::NewScene()
{
	Scene = std::make_unique<FScene>();
	Selection = NullEntity;
	ScenePath.clear();
	bModified = false;
}

bool FEditorSession::OpenScene(const std::filesystem::path& Path,
							   std::string& OutError,
							   std::vector<std::string>& OutWarnings)
{
	// Load into a new scene, so a file that fails to load leaves the current one untouched.
	auto Loaded = std::make_unique<FScene>();
	const FSceneSerializer Serializer(Types, Assets);
	FSceneLoadResult Result = Serializer.LoadFromFile(*Loaded, Path);
	OutWarnings = std::move(Result.Warnings);
	if (!Result.bSuccess)
	{
		OutError = std::move(Result.Error);
		return false;
	}
	Scene = std::move(Loaded);
	Selection = NullEntity;
	ScenePath = Path;
	bModified = false;
	return true;
}

bool FEditorSession::SaveScene()
{
	return !ScenePath.empty() && SaveSceneAs(ScenePath);
}

bool FEditorSession::SaveSceneAs(const std::filesystem::path& Path)
{
	const FSceneSerializer Serializer(Types, Assets);
	if (!Serializer.SaveSceneToFile(*Scene, Path))
	{
		return false;
	}
	ScenePath = Path;
	bModified = false;
	return true;
}
