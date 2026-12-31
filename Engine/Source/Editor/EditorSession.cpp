#include "Editor/EditorSession.h"

#include "Core/Assert.h"
#include "Core/Components.h"
#include "Core/Prefab.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>

FEditorSession::FEditorSession(const FTypeRegistry& InTypes, IAssetResolver* InAssets)
	: Types(InTypes), Assets(InAssets), Scene(std::make_unique<FScene>())
{
	ResetHistory();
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
	BeginEdit();
	const FEntity Entity = Scene->CreateEntity(std::move(Name));
	if (Scene->GetRegistry().IsValid(Parent))
	{
		Scene->SetParent(Entity, Parent);
	}
	Select(Entity);
	Record("Create Entity");
	return Entity;
}

void FEditorSession::DestroyEntity(FEntity Entity)
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		return;
	}
	BeginEdit();
	const FEntity Selected = GetSelection();
	if (Selected == Entity || Scene->IsAncestorOf(Entity, Selected))
	{
		Selection = NullEntity;
	}
	Scene->DestroyEntity(Entity);
	Record("Delete");
}

FEntity FEditorSession::DuplicateEntity(FEntity Entity)
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		return NullEntity;
	}
	BeginEdit();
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
	Record("Duplicate");
	return Result.Roots.front();
}

FEntity FEditorSession::InstantiatePrefab(const FJson& Document,
										  FEntity Parent,
										  std::string& OutError,
										  std::vector<std::string>& OutWarnings)
{
	return AddDocument(Document, Parent, "Instantiate Prefab", OutError, OutWarnings);
}

FEntity FEditorSession::InstantiateFile(const std::filesystem::path& ProjectRoot,
										const std::filesystem::path& File,
										FEntity Parent,
										std::string& OutError,
										std::vector<std::string>& OutWarnings)
{
	FPrefabDocumentResult Loaded = LoadPrefabDocument(ProjectRoot, File);
	if (!Loaded.Document)
	{
		OutError = std::move(Loaded.Error);
		OutWarnings = std::move(Loaded.Warnings);
		return NullEntity;
	}
	const FEntity Root = InstantiatePrefab(*Loaded.Document, Parent, OutError, OutWarnings);
	OutWarnings.insert(OutWarnings.begin(), Loaded.Warnings.begin(), Loaded.Warnings.end());
	return Root;
}

FEntity FEditorSession::AddDocument(const FJson& Document,
									FEntity Parent,
									const char* Description,
									std::string& OutError,
									std::vector<std::string>& OutWarnings)
{
	BeginEdit();
	const FSceneSerializer Serializer(Types, Assets);
	const FEntity Under = Scene->GetRegistry().IsValid(Parent) ? Parent : NullEntity;
	FSceneLoadResult Result = Serializer.Load(*Scene, Document, Under);
	OutWarnings = std::move(Result.Warnings);
	if (!Result.bSuccess)
	{
		OutError = std::move(Result.Error);
		return NullEntity;
	}
	if (!Result.Roots.empty())
	{
		Select(Result.Roots.front());
	}
	Record(Description);
	return Result.Roots.empty() ? NullEntity : Result.Roots.front();
}

std::string FEditorSession::CopyEntity(FEntity Entity) const
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		return std::string();
	}
	const FSceneSerializer Serializer(Types, Assets);
	const FEntity Roots[] = {Entity};
	return WriteJson(Serializer.SaveEntities(*Scene, Roots));
}

bool FEditorSession::SavePrefab(FEntity Entity, const std::filesystem::path& Path, std::string& OutError) const
{
	if (!Scene->GetRegistry().IsValid(Entity))
	{
		OutError = "There is no such entity";
		return false;
	}
	if (bPlaying)
	{
		OutError = "Stop playing first: the scene being played is not the one being edited";
		return false;
	}
	std::error_code FileError;
	if (!ScenePath.empty() && std::filesystem::equivalent(Path, ScenePath, FileError))
	{
		OutError = "That is the file of the scene itself";
		return false;
	}
	const FSceneSerializer Serializer(Types, Assets);
	const FEntity Roots[] = {Entity};
	FJson Document = Serializer.SaveEntities(*Scene, Roots);
	FJson& Components = Document["Entities"][0]["Components"];
	const FTransformComponent* Transform = Scene->GetRegistry().FindComponent<FTransformComponent>(Entity);
	if (Transform != nullptr && Components.contains("Transform"))
	{
		const float Height = Scene->GetParent(Entity).IsNull() ? Transform->Position.y : 0.0f;
		Components["Transform"]["Position"] = FJson::array({0.0f, Height, 0.0f});
	}
	if (Path.has_parent_path())
	{
		std::filesystem::create_directories(Path.parent_path(), FileError);
	}
	if (!SaveJsonFile(Path, Document))
	{
		OutError = "The file cannot be written";
		return false;
	}
	return true;
}

FEntity FEditorSession::Paste(std::string_view Text,
							  FEntity Parent,
							  std::string& OutError,
							  std::vector<std::string>& OutWarnings)
{
	OutWarnings.clear();
	const std::optional<FJson> Document = ParseJson(Text, &OutError);
	if (!Document)
	{
		return NullEntity;
	}
	return AddDocument(*Document, Parent, "Paste", OutError, OutWarnings);
}

bool FEditorSession::SetParent(FEntity Entity, FEntity NewParent, bool bKeepWorldTransform)
{
	BeginEdit();
	const glm::mat4 World = Scene->GetWorldMatrix(Entity);
	if (!Scene->SetParent(Entity, NewParent))
	{
		return false;
	}
	// Left as it is where it has not moved, rather than taken apart and put together again.
	if (bKeepWorldTransform && Scene->GetWorldMatrix(Entity) != World)
	{
		SetWorldMatrix(Entity, World);
	}
	Record("Reparent");
	return true;
}

bool FEditorSession::SetWorldMatrix(FEntity Entity, const glm::mat4& World)
{
	FRegistry& Registry = Scene->GetRegistry();
	if (!Registry.IsValid(Entity))
	{
		return false;
	}
	// A general inverse rounds the last row too, and what is left is then no transform for FromMatrix.
	const glm::mat4 Local =
		Scene->GetParent(Entity).IsNull() ? World : glm::affineInverse(Scene->GetParentMatrix(Entity)) * World;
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
	MarkModified("Transform");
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
	MarkModified("Rename");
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
		BeginEdit();
		Type.FindOrAdd(Registry, Entity);
		Record("Add " + Type.Name);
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
		BeginEdit();
		Type.Remove(Registry, Entity);
		Record("Remove " + Type.Name);
	}
	return true;
}

void FEditorSession::MarkModified(std::string_view Description)
{
	// Changes made while playing are thrown away when play ends, so there is nothing to record.
	if (bPlaying)
	{
		return;
	}
	if (!bUncommitted)
	{
		PendingDescription = Description;
		// The selection to come back to on undo. In place edits leave the entities as Current lists them.
		Current.Selection = FindSelectionIndex();
	}
	bUncommitted = true;
}

bool FEditorSession::IsModified() const
{
	return bUncommitted || Current.Version != SavedVersion;
}

// ---- Undo ----

void FEditorSession::Commit()
{
	if (bUncommitted && EditGroupDepth == 0)
	{
		Record(PendingDescription);
	}
}

void FEditorSession::BeginEditGroup(std::string_view Description)
{
	if (EditGroupDepth == 0)
	{
		Commit();
		if (!bPlaying)
		{
			Current.Selection = FindSelectionIndex();
		}
		EditGroupDescription = Description;
	}
	++EditGroupDepth;
}

void FEditorSession::EndEditGroup()
{
	PP_CHECKF(EditGroupDepth > 0, "EndEditGroup without BeginEditGroup");
	if (--EditGroupDepth == 0 && bUncommitted)
	{
		PendingDescription = EditGroupDescription;
		Commit();
	}
}

std::string FEditorSession::GetUndoDescription() const
{
	if (bUncommitted)
	{
		return PendingDescription;
	}
	return UndoStack.empty() ? std::string() : Current.Description;
}

std::string FEditorSession::GetRedoDescription() const
{
	return RedoStack.empty() ? std::string() : RedoStack.back().Description;
}

bool FEditorSession::Undo()
{
	if (bPlaying || EditGroupDepth > 0)
	{
		return false;
	}
	Commit();
	if (UndoStack.empty())
	{
		return false;
	}
	// Redo comes back to this state with the selection it has now.
	Current.Selection = FindSelectionIndex();
	RedoStack.push_back(std::move(Current));
	Current = std::move(UndoStack.back());
	UndoStack.pop_back();
	RestoreCurrent();
	return true;
}

bool FEditorSession::Redo()
{
	if (bPlaying || EditGroupDepth > 0)
	{
		return false;
	}
	Commit();
	if (RedoStack.empty())
	{
		return false;
	}
	Current.Selection = FindSelectionIndex();
	UndoStack.push_back(std::move(Current));
	Current = std::move(RedoStack.back());
	RedoStack.pop_back();
	RestoreCurrent();
	return true;
}

FEditorSession::FSnapshot FEditorSession::TakeSnapshot() const
{
	// Raw asset ids: they stay valid while the program runs, need no file access, and keep assets that have no path.
	const FSceneSerializer Serializer(Types);
	FSnapshot Snapshot;
	Snapshot.Document = Serializer.SaveScene(*Scene, &Snapshot.Entities);
	const auto Found = std::find(Snapshot.Entities.begin(), Snapshot.Entities.end(), GetSelection());
	Snapshot.Selection =
		Found != Snapshot.Entities.end() ? static_cast<int64>(Found - Snapshot.Entities.begin()) : int64(-1);
	return Snapshot;
}

void FEditorSession::RestoreCurrent()
{
	auto Restored = std::make_unique<FScene>();
	// A game that plays on in it must not find other entities by handles it kept.
	Restored->GetRegistry().InvalidateHandlesOf(Scene->GetRegistry());
	const FSceneSerializer Serializer(Types);
	const FSceneLoadResult Result = Serializer.Load(*Restored, Current.Document);
	// The session wrote the document itself, from a valid scene.
	PP_CHECKF(Result.bSuccess && Result.Entities.size() == Current.Document["Entities"].size(),
			  "An undo snapshot did not load back");
	Scene = std::move(Restored);
	Current.Entities = Result.Entities;
	const bool bHasSelection =
		Current.Selection >= 0 && static_cast<size_t>(Current.Selection) < Result.Entities.size();
	Selection = bHasSelection ? Result.Entities[static_cast<size_t>(Current.Selection)] : NullEntity;
	bUncommitted = false;
	PendingDescription.clear();
}

void FEditorSession::ResetHistory()
{
	bPlaying = false;
	bPlayingOtherScene = false;
	Current = TakeSnapshot();
	Current.Version = NextVersion++;
	SavedVersion = Current.Version;
	UndoStack.clear();
	RedoStack.clear();
	bUncommitted = false;
	PendingDescription.clear();
}

void FEditorSession::BeginEdit()
{
	Commit();
	// While playing, Current keeps the selection from before play for EndPlay; in an edit group, the selection from
	// before the group (Current no longer describes the scene after the group's first edit).
	if (!bPlaying && !bUncommitted)
	{
		Current.Selection = FindSelectionIndex();
	}
}

void FEditorSession::Record(std::string_view Description)
{
	if (bPlaying)
	{
		bUncommitted = false;
		PendingDescription.clear();
		return;
	}
	// Inside an edit group the change waits for the group's end, which records it all as one step.
	if (EditGroupDepth > 0)
	{
		bUncommitted = true;
		return;
	}
	// Copied first: Description may view PendingDescription, which is cleared next.
	std::string Name(Description);
	FSnapshot Next = TakeSnapshot();
	bUncommitted = false;
	PendingDescription.clear();
	if (Next.Document == Current.Document)
	{
		// Nothing to undo; the handles and selection still describe the scene as it is.
		Current.Entities = std::move(Next.Entities);
		Current.Selection = Next.Selection;
		return;
	}
	Next.Version = NextVersion++;
	Next.Description = std::move(Name);
	UndoStack.push_back(std::move(Current));
	if (UndoStack.size() > MaxUndoSteps)
	{
		UndoStack.pop_front();
	}
	RedoStack.clear();
	Current = std::move(Next);
}

int64 FEditorSession::FindSelectionIndex() const
{
	// Current.Entities describes the live scene whenever nothing is uncommitted, which is when this is called.
	const auto Found = std::find(Current.Entities.begin(), Current.Entities.end(), GetSelection());
	return Found != Current.Entities.end() ? static_cast<int64>(Found - Current.Entities.begin()) : int64(-1);
}

// ---- Play mode ----

bool FEditorSession::BeginPlay()
{
	if (bPlaying)
	{
		return false;
	}
	Commit();
	Current.Selection = FindSelectionIndex();
	bPlaying = true;
	return true;
}

bool FEditorSession::EndPlay()
{
	if (!bPlaying)
	{
		return false;
	}
	KeepPlaySelection();
	bPlaying = false;
	bPlayingOtherScene = false;
	RestoreCurrent();
	return true;
}

void FEditorSession::ReplacePlayScene(std::unique_ptr<FScene> Next)
{
	PP_CHECKF(bPlaying && Next != nullptr, "Only a scene that plays is replaced, and by another");
	KeepPlaySelection();
	bPlayingOtherScene = true;
	Scene = std::move(Next);
	Selection = NullEntity;
}

void FEditorSession::RestartPlayScene()
{
	PP_CHECKF(bPlaying, "Only a scene that plays starts anew");
	KeepPlaySelection();
	bPlayingOtherScene = false;
	RestoreCurrent();
}

void FEditorSession::KeepPlaySelection()
{
	if (bPlayingOtherScene)
	{
		return;
	}
	// Current.Entities still names the entities that existed before playing, by the handles they have kept since.
	const int64 Live = FindSelectionIndex();
	if (Live >= 0 || GetSelection().IsNull())
	{
		Current.Selection = Live;
	}
}

// ---- Files ----

void FEditorSession::NewScene()
{
	Scene = std::make_unique<FScene>();
	Selection = NullEntity;
	ScenePath.clear();
	ResetHistory();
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
	ResetHistory();
	return true;
}

bool FEditorSession::SaveScene()
{
	return !ScenePath.empty() && SaveSceneAs(ScenePath);
}

bool FEditorSession::SaveSceneAs(const std::filesystem::path& Path)
{
	// The scene being played is not the one being edited.
	if (bPlaying)
	{
		return false;
	}
	Commit();
	const FSceneSerializer Serializer(Types, Assets);
	if (!Serializer.SaveSceneToFile(*Scene, Path))
	{
		return false;
	}
	ScenePath = Path;
	SavedVersion = Current.Version;
	return true;
}
