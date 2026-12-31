#include "Editor/EditorSession.h"

#include "Core/Assert.h"
#include "Core/Components.h"
#include "Core/Prefab.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace
{
/** The topmost of some entities, in the order the scene has them. */
std::vector<FEntity> GetTopmostInOrder(const FScene& Scene, std::span<const FEntity> Entities)
{
	std::vector<FEntity> Topmost = Scene.GetTopmost(Entities);
	if (Topmost.size() > 1)
	{
		const std::unordered_set<FEntity> Listed(Topmost.begin(), Topmost.end());
		Topmost = Scene.GetSubtrees(Scene.GetRoots());
		std::erase_if(Topmost, [&Listed](FEntity Entity) { return !Listed.contains(Entity); });
	}
	return Topmost;
}

/** The one of Roots that Entity is or is below, or NullEntity. */
FEntity FindRootOf(const FScene& Scene, std::span<const FEntity> Roots, FEntity Entity)
{
	while (!Entity.IsNull() && std::find(Roots.begin(), Roots.end(), Entity) == Roots.end())
	{
		Entity = Scene.GetParent(Entity);
	}
	return Entity;
}

/** The same entities with Last at the end, where the selection has the one that was selected last. */
std::vector<FEntity> MoveToEnd(std::vector<FEntity> Entities, FEntity Last)
{
	if (const auto Found = std::find(Entities.begin(), Entities.end(), Last); Found != Entities.end())
	{
		std::rotate(Found, Found + 1, Entities.end());
	}
	return Entities;
}
} // namespace

FEditorSession::FEditorSession(const FTypeRegistry& InTypes, IAssetResolver* InAssets)
	: Types(InTypes), Assets(InAssets), Scene(std::make_unique<FScene>())
{
	ResetHistory();
}

FEntity FEditorSession::GetSelection() const
{
	const FRegistry& Registry = Scene->GetRegistry();
	const auto Last = std::find_if(
		Selection.rbegin(), Selection.rend(), [&Registry](FEntity Entity) { return Registry.IsValid(Entity); });
	return Last != Selection.rend() ? *Last : NullEntity;
}

std::vector<FEntity> FEditorSession::GetSelectedEntities() const
{
	std::vector<FEntity> Entities = Selection;
	std::erase_if(Entities, [this](FEntity Entity) { return !Scene->GetRegistry().IsValid(Entity); });
	return Entities;
}

std::vector<FEntity> FEditorSession::GetSelectedRoots() const
{
	return GetTopmostInOrder(*Scene, Selection);
}

FEntity FEditorSession::GetSelectedRoot() const
{
	return FindRootOf(*Scene, Scene->GetTopmost(Selection), GetSelection());
}

bool FEditorSession::IsSelected(FEntity Entity) const
{
	return Scene->GetRegistry().IsValid(Entity) &&
		   std::find(Selection.begin(), Selection.end(), Entity) != Selection.end();
}

void FEditorSession::Select(FEntity Entity)
{
	SetSelection({&Entity, 1});
}

void FEditorSession::SetSelection(std::span<const FEntity> Entities)
{
	std::vector<FEntity> Selected;
	std::unordered_set<FEntity> Taken;
	// From the end, since the last place of one that is repeated is the one that counts.
	for (auto Entity = Entities.rbegin(); Entity != Entities.rend(); ++Entity)
	{
		if (Scene->GetRegistry().IsValid(*Entity) && Taken.insert(*Entity).second)
		{
			Selected.push_back(*Entity);
		}
	}
	std::reverse(Selected.begin(), Selected.end());
	Selection = std::move(Selected);
}

void FEditorSession::ToggleSelected(FEntity Entity)
{
	std::vector<FEntity> Selected = GetSelectedEntities();
	if (std::erase(Selected, Entity) == 0)
	{
		Selected.push_back(Entity);
	}
	SetSelection(Selected);
}

void FEditorSession::SelectAll()
{
	SetSelection(Scene->GetSubtrees(Scene->GetRoots()));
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
	DestroyEntities({&Entity, 1});
}

void FEditorSession::DestroyEntities(std::span<const FEntity> Entities)
{
	const std::vector<FEntity> Topmost = Scene->GetTopmost(Entities);
	if (Topmost.empty())
	{
		return;
	}
	BeginEdit();
	for (FEntity Entity : Topmost)
	{
		Scene->DestroyEntity(Entity);
	}
	Selection = GetSelectedEntities();
	Record("Delete");
}

FEntity FEditorSession::DuplicateEntity(FEntity Entity)
{
	const std::vector<FEntity> Copies = DuplicateEntities({&Entity, 1});
	return Copies.empty() ? NullEntity : Copies.front();
}

std::vector<FEntity> FEditorSession::DuplicateEntities(std::span<const FEntity> Entities)
{
	const std::vector<FEntity> Originals = GetTopmostInOrder(*Scene, Entities);
	if (Originals.empty())
	{
		return {};
	}
	BeginEdit();
	// A prefab of them all, loaded again: the serializer remaps references into the copies.
	const FSceneSerializer Serializer(Types, Assets);
	const FSceneLoadResult Result = Serializer.Load(*Scene, Serializer.SaveEntities(*Scene, Originals));
	if (!Result.bSuccess || Result.Roots.size() != Originals.size())
	{
		return {};
	}
	const FEntity Selected = GetSelectedRoot();
	FEntity Last = Result.Roots.back();
	for (size_t Index = 0; Index < Originals.size(); ++Index)
	{
		Scene->SetParent(Result.Roots[Index], Scene->GetParent(Originals[Index]));
		if (Originals[Index] == Selected)
		{
			Last = Result.Roots[Index];
		}
	}
	SetSelection(MoveToEnd(Result.Roots, Last));
	Record("Duplicate");
	return Result.Roots;
}

FEntity FEditorSession::GroupEntities(std::span<const FEntity> Entities, const glm::vec3& Position)
{
	const std::vector<FEntity> Members = GetTopmostInOrder(*Scene, Entities);
	if (Members.empty())
	{
		return NullEntity;
	}
	BeginEdit();
	const FEntity Parent = Scene->GetParent(Members.front());
	const bool bSameParent =
		std::all_of(Members.begin(), Members.end(), [&](FEntity Member) { return Scene->GetParent(Member) == Parent; });
	const FEntity Group = Scene->CreateEntity("Group");
	if (bSameParent && !Parent.IsNull())
	{
		Scene->SetParent(Group, Parent);
	}
	// Turned and scaled as its parent is, so that what is in it need not make up for that.
	const glm::vec4 Local = glm::affineInverse(Scene->GetParentMatrix(Group)) * glm::vec4(Position, 1.0f);
	Scene->GetRegistry().GetComponent<FTransformComponent>(Group).Position = glm::vec3(Local);
	for (FEntity Member : Members)
	{
		MoveToParent(Member, Group, true);
	}
	Select(Group);
	Record("Group");
	return Group;
}

bool FEditorSession::IsGroup(FEntity Entity) const
{
	if (Scene->GetChildren(Entity).empty())
	{
		return false;
	}
	const std::vector<std::unique_ptr<FComponentTypeInfo>>& Components = Types.GetComponentTypes();
	return std::none_of(Components.begin(),
						Components.end(),
						[&](const std::unique_ptr<FComponentTypeInfo>& Type)
						{
							return Type->ComponentTypeId != GetComponentTypeId<FTransformComponent>() &&
								   Type->Has(Scene->GetRegistry(), Entity);
						});
}

bool FEditorSession::UngroupEntities(std::span<const FEntity> Entities)
{
	std::vector<FEntity> Groups = GetTopmostInOrder(*Scene, Entities);
	std::erase_if(Groups, [this](FEntity Entity) { return !IsGroup(Entity); });
	if (Groups.empty())
	{
		return false;
	}
	BeginEdit();
	std::vector<FEntity> Freed;
	for (FEntity Group : Groups)
	{
		// A copy: moving one takes it out of the list.
		const std::vector<FEntity> Members = Scene->GetChildren(Group);
		const FEntity Parent = Scene->GetParent(Group);
		for (FEntity Member : Members)
		{
			MoveToParent(Member, Parent, true);
		}
		Freed.insert(Freed.end(), Members.begin(), Members.end());
		Scene->DestroyEntity(Group);
	}
	SetSelection(Freed);
	Record("Ungroup");
	return true;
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
		SetSelection(MoveToEnd(Result.Roots, Result.Roots.front()));
	}
	Record(Description);
	return Result.Roots.empty() ? NullEntity : Result.Roots.front();
}

std::string FEditorSession::CopyEntity(FEntity Entity) const
{
	return CopyEntities({&Entity, 1});
}

std::string FEditorSession::CopyEntities(std::span<const FEntity> Entities) const
{
	const std::vector<FEntity> Roots = GetTopmostInOrder(*Scene, Entities);
	if (Roots.empty())
	{
		return std::string();
	}
	const FSceneSerializer Serializer(Types, Assets);
	std::vector<FEntity> Saved;
	FJson Document = Serializer.SaveEntities(*Scene, Roots, &Saved);

	const FEntity Parent = Scene->GetParent(FindRootOf(*Scene, Roots, Entities.back()));
	const glm::mat4 ToParent =
		Parent.IsNull() ? glm::mat4(1.0f) : glm::mat4(glm::affineInverse(Scene->GetWorldMatrix(Parent)));
	for (size_t Index = 0; Index < Saved.size(); ++Index)
	{
		const FEntity Entity = Saved[Index];
		FJson& Written = Document["Entities"][Index];
		if (Written.contains("Parent") || Scene->GetParent(Entity) == Parent ||
			Scene->GetRegistry().HasComponent<FBoneAttachmentComponent>(Entity))
		{
			continue;
		}
		if (const std::optional<FTransformComponent> Transform =
				FTransformComponent::FromMatrix(ToParent * Scene->GetWorldMatrix(Entity)))
		{
			FScene Scratch;
			const FEntity Moved = Scratch.CreateEntity();
			Scratch.GetRegistry().GetComponent<FTransformComponent>(Moved) = *Transform;
			const auto NoEntities = [](FEntity) { return FJson(); };
			Written["Components"]["Transform"] = Serializer.SaveComponents(Scratch, Moved, NoEntities)["Transform"];
		}
	}
	return WriteJson(Document);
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
	return SetParents({&Entity, 1}, NewParent, bKeepWorldTransform);
}

bool FEditorSession::SetParents(std::span<const FEntity> Entities, FEntity NewParent, bool bKeepWorldTransform)
{
	BeginEdit();
	bool bMoved = false;
	for (FEntity Entity : GetTopmostInOrder(*Scene, Entities))
	{
		bMoved |= MoveToParent(Entity, NewParent, bKeepWorldTransform);
	}
	if (bMoved)
	{
		Record("Reparent");
	}
	return bMoved;
}

bool FEditorSession::MoveToParent(FEntity Entity, FEntity NewParent, bool bKeepWorldTransform)
{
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
		Current.Selection = FindSelection(Current.Entities);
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
			Current.Selection = FindSelection(Current.Entities);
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
	Current.Selection = FindSelection(Current.Entities);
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
	Current.Selection = FindSelection(Current.Entities);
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
	Snapshot.Selection = FindSelection(Snapshot.Entities);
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
	Selection.clear();
	for (size_t Index : Current.Selection)
	{
		Selection.push_back(Result.Entities[Index]);
	}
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
		Current.Selection = FindSelection(Current.Entities);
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

std::vector<size_t> FEditorSession::FindSelection(const std::vector<FEntity>& Entities) const
{
	std::vector<size_t> Indices;
	const std::vector<FEntity> Selected = GetSelectedEntities();
	if (Selected.empty())
	{
		return Indices;
	}
	std::unordered_map<FEntity, size_t> Places;
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		Places.emplace(Entities[Index], Index);
	}
	for (FEntity Entity : Selected)
	{
		if (const auto Found = Places.find(Entity); Found != Places.end())
		{
			Indices.push_back(Found->second);
		}
	}
	return Indices;
}

// ---- Play mode ----

bool FEditorSession::BeginPlay()
{
	if (bPlaying)
	{
		return false;
	}
	Commit();
	Current.Selection = FindSelection(Current.Entities);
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
	Selection.clear();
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
	std::vector<size_t> Live = FindSelection(Current.Entities);
	if (!Live.empty() || GetSelection().IsNull())
	{
		Current.Selection = std::move(Live);
	}
}

// ---- Files ----

void FEditorSession::NewScene()
{
	Scene = std::make_unique<FScene>();
	Selection.clear();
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
	Selection.clear();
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
