#include "Editor/EditorSession.h"

#include "Core/Assert.h"
#include "Core/Components.h"
#include "Core/LandscapeLibrary.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <charconv>
#include <map>
#include <system_error>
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

/** The entities from Root on by the names on the way to them, with numbers for those of the same name. */
std::map<std::vector<std::string>, FEntity> GetPaths(const FScene& Scene, FEntity Root)
{
	std::map<std::vector<std::string>, FEntity> Paths;
	const auto Add = [&](const auto& Self, FEntity Entity, const std::vector<std::string>& Path) -> void
	{
		Paths.emplace(Path, Entity);
		std::map<std::string, int32> Repeated;
		for (const FEntity Child : Scene.GetChildren(Entity))
		{
			const FNameComponent* const Name = Scene.GetRegistry().FindComponent<FNameComponent>(Child);
			const std::string Text = Name != nullptr ? Name->Name : std::string();
			std::vector<std::string> Below = Path;
			Below.push_back(std::to_string(Repeated[Text]++) + " " + Text);
			Self(Self, Child, Below);
		}
	};
	Add(Add, Root, {});
	return Paths;
}

/** The Ids that the entities from Root on have in a prefab, for those that are there under the same names. */
std::unordered_map<FEntity, int64> MatchParts(const FPrefabBaseline& Prefab, const FScene& Scene, FEntity Root)
{
	std::unordered_map<FEntity, int64> Ids;
	const std::map<std::vector<std::string>, FEntity> Old = GetPaths(Prefab.Scene, Prefab.Root);
	for (const auto& [Path, Entity] : GetPaths(Scene, Root))
	{
		const auto Found = Old.find(Path);
		const FDocumentIdComponent* const Id =
			Found != Old.end() ? Prefab.Scene.GetRegistry().FindComponent<FDocumentIdComponent>(Found->second)
							   : nullptr;
		if (Id != nullptr)
		{
			Ids.emplace(Entity, Id->Id);
		}
	}
	return Ids;
}

/** True if a document has an instance of Reference in it, however deep. */
bool IsInPrefab(FPrefabLibrary& Prefabs, const FJson& Document, std::string_view Reference, const FTypeRegistry& Types)
{
	std::string Error;
	const std::unique_ptr<FPrefabBaseline> Made = Prefabs.MakeBaseline(Document, Reference, Types, Error);
	return Made != nullptr && Made->bContainsItself;
}

/** What a document calls an entity, or an empty string. */
std::string FindReference(const FSavedEntities& Saved, FEntity Entity)
{
	const auto Found = std::find(Saved.Entities.begin(), Saved.Entities.end(), Entity);
	return Found != Saved.Entities.end() ? Saved.References[static_cast<size_t>(Found - Saved.Entities.begin())]
										 : std::string();
}

/** The entity that a document calls so, or NullEntity. */
FEntity FindReferenced(const FSavedEntities& Saved, const std::string& Reference)
{
	const auto Found = std::find(Saved.References.begin(), Saved.References.end(), Reference);
	return Found != Saved.References.end() ? Saved.Entities[static_cast<size_t>(Found - Saved.References.begin())]
										   : NullEntity;
}

/** Writes a prefab, in a new folder if need be. */
bool WritePrefabFile(const std::filesystem::path& Path, const FJson& Document)
{
	std::error_code Error;
	if (Path.has_parent_path())
	{
		std::filesystem::create_directories(Path.parent_path(), Error);
	}
	return SaveJsonFile(Path, Document);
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

FPrefabDocumentResult FEditorSession::LoadFile(const std::filesystem::path& ProjectRoot,
											   const std::filesystem::path& File)
{
	FPrefabLibrary* const Prefabs = GetPrefabs();
	FPrefabDocumentResult Loaded;
	Loaded.Document = Prefabs != nullptr ? MakeInstanceDocument(Types, *Prefabs, File) : std::nullopt;
	if (!Loaded.Document)
	{
		return LoadPrefabDocument(ProjectRoot, File);
	}
	const std::optional<std::string> Own = ScenePath.empty() ? std::nullopt : Prefabs->GetReference(ScenePath);
	if (Own && IsInPrefab(*Prefabs, *Loaded.Document, *Own, Types))
	{
		Loaded.Document.reset();
		Loaded.Error = "It is the prefab that is open, or has an instance of it in it";
	}
	return Loaded;
}

FEntity FEditorSession::InstantiateFile(const std::filesystem::path& ProjectRoot,
										const std::filesystem::path& File,
										FEntity Parent,
										std::string& OutError,
										std::vector<std::string>& OutWarnings)
{
	FPrefabDocumentResult Loaded = LoadFile(ProjectRoot, File);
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
	FSavedEntities Saved;
	FJson Document = Serializer.SaveEntities(*Scene, Roots, &Saved);

	const FEntity Parent = Scene->GetParent(FindRootOf(*Scene, Roots, Entities.back()));
	const glm::mat4 ToParent =
		Parent.IsNull() ? glm::mat4(1.0f) : glm::mat4(glm::affineInverse(Scene->GetWorldMatrix(Parent)));
	for (size_t Index = 0; Index < Saved.Entries.size(); ++Index)
	{
		const FEntity Entity = Saved.Entries[Index];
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

bool FEditorSession::SavePrefab(FEntity Entity,
								const std::filesystem::path& Path,
								std::string& OutError,
								FEntity* OutInstance)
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
	FPrefabLibrary* const Prefabs = GetPrefabs();
	const std::optional<std::string> Reference = Prefabs != nullptr ? Prefabs->GetReference(Path) : std::nullopt;
	if (Reference && GetPrefabInstance(Entity) == Entity && GetPrefab(Entity) == *Reference)
	{
		return ApplyPrefab(Entity, OutError, OutInstance);
	}
	Entity = RefreshPrefabsAround(Entity);
	BeginEdit();

	// Instances of a prefab that is replaced keep their changes of what is still there, by its name.
	FSaveOptions Options;
	std::unordered_map<FEntity, int64> Ids;
	if (const FPrefabBaseline* const Old = Reference ? Prefabs->FindBaseline(*Reference, Types) : nullptr)
	{
		Ids = MatchParts(*Old, *Scene, Entity);
		Options.NextId = Old->NextId;
	}
	Options.ChooseId = [&Ids](FEntity Part)
	{
		const auto Found = Ids.find(Part);
		return Found != Ids.end() ? std::optional<int64>(Found->second) : std::nullopt;
	};
	const FSceneSerializer Serializer(Types, Assets);
	FSavedEntities Saved;
	FJson Document = Serializer.SaveEntities(*Scene, {&Entity, 1}, &Saved, Options);
	FSceneSerializer::SetNextId(Document, Options.NextId);
	FJson& Components = Document["Entities"][0]["Components"];
	const FTransformComponent* Transform = Scene->GetRegistry().FindComponent<FTransformComponent>(Entity);
	if (Transform != nullptr && Components.contains("Transform"))
	{
		const float Height = Scene->GetParent(Entity).IsNull() ? Transform->Position.y : 0.0f;
		Components["Transform"]["Position"] = FJson::array({0.0f, Height, 0.0f});
	}
	if (Reference)
	{
		return FinishPrefab(Entity, *Reference, std::move(Document), Saved, "Create Prefab", OutError, OutInstance);
	}
	if (!WritePrefabFile(Path, Document))
	{
		OutError = "The file cannot be written";
		return false;
	}
	return true;
}

FEntity FEditorSession::GetPrefabInstance(FEntity Entity) const
{
	return Scene->GetRegistry().IsValid(Entity) ? FindPrefabInstance(*Scene, Entity) : NullEntity;
}

std::string FEditorSession::GetPrefab(FEntity Entity) const
{
	return Scene->GetRegistry().IsValid(Entity) ? GetPrefabOf(*Scene, Entity) : std::string();
}

FJson FEditorSession::GetPrefabChanges(FEntity Entity) const
{
	return GetPrefabInstance(Entity).IsNull() ? FJson::object()
											  : FSceneSerializer(Types, Assets).GetPrefabChanges(*Scene, Entity);
}

bool FEditorSession::ApplyPrefab(FEntity Entity, std::string& OutError, FEntity* OutInstance)
{
	if (bPlaying)
	{
		OutError = "Stop playing first: the scene being played is not the one being edited";
		return false;
	}
	const FEntity Instance = GetPrefabInstance(RefreshPrefabsAround(Entity));
	if (Instance.IsNull())
	{
		OutError = "It is no instance of a prefab";
		return false;
	}
	const std::string Reference = GetPrefab(Instance);
	FPrefabLibrary& Prefabs = *GetPrefabs();
	const FPrefabBaseline* const Old = Prefabs.FindBaseline(Reference, Types);
	if (Old == nullptr)
	{
		OutError = "The prefab \"" + Reference + "\" cannot be read";
		return false;
	}
	BeginEdit();

	FSaveOptions Options;
	Options.PrefabOf = Instance;
	Options.NextId = Old->NextId;
	Options.ChooseId = [this, Instance, Old](FEntity Part) -> std::optional<int64>
	{
		if (Part == Instance)
		{
			return Old->RootId;
		}
		const FPrefabLinksComponent* const Links = Scene->GetRegistry().FindComponent<FPrefabLinksComponent>(Part);
		if (Links == nullptr || Links->Links.empty() || Links->Links.front().Instance != Instance)
		{
			return std::nullopt;
		}
		int64 Id = 0;
		const std::string& Text = Links->Links.front().Part;
		const auto [End, Error] = std::from_chars(Text.data(), Text.data() + Text.size(), Id);
		return Error == std::errc() && End == Text.data() + Text.size() ? std::optional<int64>(Id) : std::nullopt;
	};
	const FSceneSerializer Serializer(Types, Assets);
	FSavedEntities Saved;
	FJson Document = Serializer.SaveEntities(*Scene, {&Instance, 1}, &Saved, Options);
	FSceneSerializer::SetNextId(Document, Options.NextId);
	// It stands where it did, whatever it is called here.
	FJson& Root = Document["Entities"][0];
	const auto NoEntities = [](FEntity) { return FJson(); };
	const FJson Before = Serializer.SaveComponents(Old->Scene, Old->Root, NoEntities)["Transform"];
	Root["Name"] = Old->Scene.GetRegistry().GetComponent<FNameComponent>(Old->Root).Name;
	Root["Components"]["Transform"]["Position"] = Before["Position"];
	Root["Components"]["Transform"]["Rotation"] = Before["Rotation"];
	return FinishPrefab(Instance, Reference, std::move(Document), Saved, "Apply to Prefab", OutError, OutInstance);
}

bool FEditorSession::FinishPrefab(FEntity Instance,
								  const std::string& Reference,
								  FJson Document,
								  const FSavedEntities& Saved,
								  const char* Description,
								  std::string& OutError,
								  FEntity* OutInstance)
{
	FPrefabLibrary& Prefabs = *GetPrefabs();
	const std::unique_ptr<FPrefabBaseline> Baseline = Prefabs.MakeBaseline(Document, Reference, Types, OutError);
	if (!Baseline)
	{
		return false;
	}
	if (Baseline->bContainsItself)
	{
		OutError = "The prefab \"" + Reference + "\" would have an instance of itself in it";
		return false;
	}
	FPrefabChange Change{Reference, std::nullopt, Document};
	std::string NoError;
	if (const FJson* const Old = Prefabs.FindDocument(Reference, NoError))
	{
		Change.Before = *Old;
	}
	if (!WritePrefabFile(Prefabs.GetProjectRoot() / PathFromUtf8(Reference), Document))
	{
		OutError = "The file cannot be written";
		return false;
	}

	// What was added is a part of it from now on.
	FRegistry& Registry = Scene->GetRegistry();
	for (size_t Index = 0; Index < Saved.Entities.size(); ++Index)
	{
		const FEntity Entity = Saved.Entities[Index];
		FPrefabLinksComponent* const Found = Registry.FindComponent<FPrefabLinksComponent>(Entity);
		std::vector<FPrefabLink>& Links =
			Found != nullptr ? Found->Links : Registry.AddComponent<FPrefabLinksComponent>(Entity).Links;
		FPrefabLink Link{Instance, Entity == Instance ? std::string() : Saved.References[Index], {}};
		Link.Prefab = Entity == Instance ? Reference : std::string();
		if (Links.empty() || Links.front().Instance != Instance || Links.front().Part != Link.Part ||
			Links.front().Prefab != Link.Prefab)
		{
			Links.insert(Links.begin(), std::move(Link));
		}
	}
	AssignDocumentIds(*Scene);
	bool bHasOthers = false;
	Registry.ForEach<FPrefabLinksComponent>(
		[&](FEntity, const FPrefabLinksComponent& Links)
		{
			bHasOthers = bHasOthers || std::any_of(Links.Links.begin(),
												   Links.Links.end(),
												   [&](const FPrefabLink& Link)
												   { return Link.Prefab == Reference && Link.Instance != Instance; });
		});
	if (bHasOthers)
	{
		// The others by what differs from the prefab that they are made of, before there is another one.
		FSaveOptions Options;
		Options.Changed = Instance;
		Options.ChangedBaseline = Baseline.get();
		FSavedEntities InScene;
		const FJson SceneDocument =
			FSceneSerializer(Types, nullptr, &Prefabs).SaveEntities(*Scene, Scene->GetRoots(), &InScene, Options);
		Prefabs.Set(Reference, std::move(Document));
		Instance = RebuildScene(SceneDocument, InScene, Instance);
	}
	else
	{
		Prefabs.Set(Reference, std::move(Document));
	}
	if (OutInstance != nullptr)
	{
		*OutInstance = Instance;
	}
	PendingPrefabs.push_back(std::move(Change));
	Record(Description);
	return true;
}

void FEditorSession::RestorePrefab(const FPrefabChange& Change, bool bUndo)
{
	FPrefabLibrary& Prefabs = *GetPrefabs();
	const std::filesystem::path File = Prefabs.GetProjectRoot() / PathFromUtf8(Change.Reference);
	const std::optional<FJson>& Expected = bUndo ? std::optional<FJson>(Change.After) : Change.Before;
	const std::optional<FJson>& Wanted = bUndo ? Change.Before : std::optional<FJson>(Change.After);
	if (!Wanted)
	{
		return;
	}
	std::error_code Error;
	const std::optional<FJson> Now =
		std::filesystem::exists(File, Error) ? LoadJsonFile(File, nullptr) : std::optional<FJson>();
	if (Now && Expected && *Now != *Expected && *Now != *Wanted)
	{
		PP_LOG(Editor,
			   Warning,
			   "The prefab \"%s\" stays as it is: it was changed by something else since",
			   Change.Reference.c_str());
		// The scene that is restored next is about the prefab as it is now.
		Prefabs.Refresh(Types);
		return;
	}
	if (!WritePrefabFile(File, *Wanted))
	{
		PP_LOG(Editor, Error, "The prefab \"%s\" cannot be written", Change.Reference.c_str());
	}
	Prefabs.Set(Change.Reference, *Wanted);
}

bool FEditorSession::RevertPrefab(FEntity Entity, FEntity* OutInstance)
{
	const FEntity Instance = GetPrefabInstance(Entity);
	if (Instance.IsNull() || GetPrefabs() == nullptr)
	{
		return false;
	}
	BeginEdit();
	FSaveOptions Options;
	Options.Reverted = Instance;
	FSavedEntities Saved;
	const FJson Document =
		FSceneSerializer(Types, nullptr, GetPrefabs()).SaveEntities(*Scene, Scene->GetRoots(), &Saved, Options);
	const FEntity Reverted = RebuildScene(Document, Saved, Instance);
	if (OutInstance != nullptr)
	{
		*OutInstance = Reverted;
	}
	Record("Revert to Prefab");
	return true;
}

bool FEditorSession::RevertToPrefab(FEntity Entity, std::string_view Component, std::string_view Property)
{
	const FEntity Instance = GetPrefabInstance(Entity);
	const FComponentTypeInfo* const Type = Types.FindComponentType(Component);
	const FPrefabBaseline* const Baseline = Instance.IsNull() || GetPrefabs() == nullptr || Type == nullptr
												? nullptr
												: GetPrefabs()->FindBaseline(GetPrefab(Instance), Types);
	if (Baseline == nullptr || (!Property.empty() && Type->FindProperty(Property) == nullptr))
	{
		return false;
	}
	FRegistry& Registry = Scene->GetRegistry();
	std::unordered_map<std::string, FEntity> Parts;
	Registry.ForEach<FPrefabLinksComponent>(
		[&](FEntity Part, const FPrefabLinksComponent& Links)
		{
			for (const FPrefabLink& Link : Links.Links)
			{
				if (Link.Instance == Instance)
				{
					Parts.emplace(Link.Part, Part);
					break;
				}
			}
		});
	const auto Own =
		std::find_if(Parts.begin(), Parts.end(), [Entity](const auto& Part) { return Part.second == Entity; });
	const auto Base = Own != Parts.end() ? Baseline->EntityByPart.find(Own->first) : Baseline->EntityByPart.end();
	if (Base == Baseline->EntityByPart.end())
	{
		return false;
	}
	BeginEdit();
	if (!Type->Has(Baseline->Scene.GetRegistry(), Base->second))
	{
		Type->Remove(Registry, Entity);
	}
	else
	{
		const FSceneSerializer Serializer(Types, nullptr);
		const auto WritePart = [Baseline](FEntity Target)
		{
			const auto Found = Baseline->PartByEntity.find(Target);
			return Found != Baseline->PartByEntity.end() ? FJson(Found->second) : FJson(nullptr);
		};
		const auto ReadPart = [&Parts](const FJson& Json) -> std::optional<FEntity>
		{
			const auto Found = Parts.find(Json.get<std::string>());
			return Found != Parts.end() ? Found->second : NullEntity;
		};
		FJson Values = Serializer.SaveComponents(Baseline->Scene, Base->second, WritePart)[Type->Name];
		if (!Property.empty() && Type->Has(Registry, Entity))
		{
			Values = FJson{{std::string(Property), Values[std::string(Property)]}};
		}
		Serializer.LoadComponents(*Scene, Entity, FJson{{Type->Name, Values}}, ReadPart, "Revert");
	}
	Record("Revert " + std::string(Property.empty() ? Component : Property));
	return true;
}

bool FEditorSession::BreakPrefabLink(FEntity Entity)
{
	const FEntity Instance = GetPrefabInstance(Entity);
	if (Instance.IsNull())
	{
		return false;
	}
	BeginEdit();
	::BreakPrefabLink(*Scene, Instance);
	Record("Break Prefab Link");
	return true;
}

bool FEditorSession::RefreshPrefabs()
{
	FPrefabLibrary* const Prefabs = GetPrefabs();
	if (Prefabs == nullptr || bPlaying || EditGroupDepth > 0 || !Prefabs->HaveFilesChanged())
	{
		return false;
	}
	Commit();
	bool bHasInstances = false;
	Scene->GetRegistry().ForEach<FPrefabLinksComponent>([&bHasInstances](FEntity, const FPrefabLinksComponent&)
														{ bHasInstances = true; });
	Prefabs->Refresh(Types);
	if (!bHasInstances)
	{
		return false;
	}
	Current.Selection = FindSelection(Current.Saved);
	RestoreCurrent();
	// As the scene is now, without changes that are the prefab's too: it is no step, and nothing to save.
	FSnapshot Now = TakeSnapshot();
	Current.Document = std::move(Now.Document);
	Current.Saved = std::move(Now.Saved);
	return true;
}

FEntity FEditorSession::RefreshPrefabsAround(FEntity Entity)
{
	Commit();
	const std::string Reference = FindReference(Current.Saved, Entity);
	return RefreshPrefabs() ? FindReferenced(Current.Saved, Reference) : Entity;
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
		Current.Selection = FindSelection(Current.Saved);
	}
	bUncommitted = true;
}

// ---- Landscapes ----

bool FEditorSession::ChangeLandscape(FLandscapeId Id,
									 std::shared_ptr<const FLandscape> Ground,
									 std::string_view Description)
{
	std::shared_ptr<const FLandscape> Before = Landscapes != nullptr ? Landscapes->Find(Id) : nullptr;
	if (bPlaying || Before == nullptr || Ground == nullptr)
	{
		return false;
	}
	if (Before == Ground)
	{
		return true;
	}
	MarkModified(Description);
	const auto Found = std::find_if(PendingLandscapes.begin(),
									PendingLandscapes.end(),
									[Id](const FLandscapeChange& Change) { return Change.Id == Id; });
	if (Found != PendingLandscapes.end())
	{
		Found->After = Ground;
	}
	else
	{
		PendingLandscapes.push_back({Id, std::move(Before), Ground});
	}
	Landscapes->Replace(Id, std::move(Ground));
	return true;
}

bool FEditorSession::SaveLandscapes()
{
	if (Landscapes == nullptr || GetPrefabs() == nullptr)
	{
		return true;
	}
	bool bSaved = true;
	for (const FLandscapeId Id : Landscapes->GetModified())
	{
		const std::string Reference = Assets->GetAssetPath(EAssetType::Landscape, Id);
		if (SaveLandscapeToFile(*Landscapes->Find(Id), GetPrefabs()->GetProjectRoot() / PathFromUtf8(Reference)))
		{
			Landscapes->MarkSaved(Id);
		}
		else
		{
			PP_LOG(Editor, Error, "The landscape \"%s\" cannot be written", Reference.c_str());
			bSaved = false;
		}
	}
	return bSaved;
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
			Current.Selection = FindSelection(Current.Saved);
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
	Current.Selection = FindSelection(Current.Saved);
	RedoStack.push_back(std::move(Current));
	const std::vector<FPrefabChange>& Changes = RedoStack.back().Prefabs;
	std::for_each(
		Changes.rbegin(), Changes.rend(), [this](const FPrefabChange& Change) { RestorePrefab(Change, true); });
	for (const FLandscapeChange& Change : RedoStack.back().Landscapes)
	{
		Landscapes->Replace(Change.Id, Change.Before);
	}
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
	Current.Selection = FindSelection(Current.Saved);
	UndoStack.push_back(std::move(Current));
	Current = std::move(RedoStack.back());
	RedoStack.pop_back();
	for (const FPrefabChange& Change : Current.Prefabs)
	{
		RestorePrefab(Change, false);
	}
	for (const FLandscapeChange& Change : Current.Landscapes)
	{
		Landscapes->Replace(Change.Id, Change.After);
	}
	RestoreCurrent();
	return true;
}

FEditorSession::FSnapshot FEditorSession::TakeSnapshot() const
{
	// Raw asset ids: they stay valid while the program runs, need no file access, and keep assets that have no path.
	FSnapshot Snapshot;
	Snapshot.Document = FSceneSerializer(Types, nullptr, GetPrefabs()).SaveScene(*Scene, &Snapshot.Saved);
	Snapshot.Selection = FindSelection(Snapshot.Saved);
	return Snapshot;
}

void FEditorSession::RestoreCurrent()
{
	Current.Saved = ReplaceScene(Current.Document, Current.Selection);
	bUncommitted = false;
	PendingDescription.clear();
}

FEntity FEditorSession::RebuildScene(const FJson& Document, const FSavedEntities& Saved, FEntity Entity)
{
	const std::string Reference = FindReference(Saved, Entity);
	return FindReferenced(ReplaceScene(Document, FindSelection(Saved)), Reference);
}

FSavedEntities FEditorSession::ReplaceScene(const FJson& Document, std::span<const std::string> Selected)
{
	auto Restored = std::make_unique<FScene>();
	// A game that plays on in it must not find other entities by handles it kept.
	Restored->GetRegistry().InvalidateHandlesOf(Scene->GetRegistry());
	Restored->SetNextDocumentId(Scene->GetNextDocumentId());
	FSceneLoadResult Result = FSceneSerializer(Types, nullptr, GetPrefabs()).Load(*Restored, Document);
	// The session wrote the document itself, from a valid scene.
	PP_CHECKF(Result.bSuccess, "A document of the session did not load back");
	Scene = std::move(Restored);
	std::unordered_map<std::string_view, FEntity> Places;
	for (size_t Index = 0; Index < Result.Entities.size(); ++Index)
	{
		Places.emplace(Result.References[Index], Result.Entities[Index]);
	}
	Selection.clear();
	for (const std::string& Reference : Selected)
	{
		// A prefab may have lost a part meanwhile.
		if (const auto Found = Places.find(Reference); Found != Places.end())
		{
			Selection.push_back(Found->second);
		}
	}
	return FSavedEntities{std::move(Result.Entities), std::move(Result.References), {}};
}

void FEditorSession::ResetHistory()
{
	bPlaying = false;
	bPlayingOtherScene = false;
	AssignDocumentIds(*Scene);
	Current = TakeSnapshot();
	Current.Version = NextVersion++;
	SavedVersion = Current.Version;
	UndoStack.clear();
	RedoStack.clear();
	bUncommitted = false;
	PendingDescription.clear();
	PendingLandscapes.clear();
	if (Landscapes != nullptr)
	{
		Landscapes->RevertModified();
	}
}

void FEditorSession::BeginEdit()
{
	Commit();
	// While playing, Current keeps the selection from before play for EndPlay; in an edit group, the selection from
	// before the group (Current no longer describes the scene after the group's first edit).
	if (!bPlaying && !bUncommitted)
	{
		Current.Selection = FindSelection(Current.Saved);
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
	AssignDocumentIds(*Scene);
	FSnapshot Next = TakeSnapshot();
	bUncommitted = false;
	PendingDescription.clear();
	Next.Prefabs = std::exchange(PendingPrefabs, {});
	Next.Landscapes = std::exchange(PendingLandscapes, {});
	if (Next.Document == Current.Document && Next.Landscapes.empty())
	{
		// Nothing to undo; the handles and selection still describe the scene as it is.
		Current.Saved = std::move(Next.Saved);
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

std::vector<std::string> FEditorSession::FindSelection(const FSavedEntities& Saved) const
{
	std::vector<std::string> References;
	const std::vector<FEntity> Selected = GetSelectedEntities();
	if (Selected.empty())
	{
		return References;
	}
	std::unordered_map<FEntity, size_t> Places;
	for (size_t Index = 0; Index < Saved.Entities.size(); ++Index)
	{
		Places.emplace(Saved.Entities[Index], Index);
	}
	for (FEntity Entity : Selected)
	{
		if (const auto Found = Places.find(Entity); Found != Places.end())
		{
			References.push_back(Saved.References[Found->second]);
		}
	}
	return References;
}

// ---- Play mode ----

bool FEditorSession::BeginPlay()
{
	if (bPlaying)
	{
		return false;
	}
	RefreshPrefabs();
	Commit();
	Current.Selection = FindSelection(Current.Saved);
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
	// Current.Saved still names the entities that existed before playing, by the handles they have kept since.
	std::vector<std::string> Live = FindSelection(Current.Saved);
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
	// The scene that is open needs its prefabs as they were, until it has the changed ones or is gone.
	if (!bPlaying)
	{
		RefreshPrefabs();
	}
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
	if (!SaveLandscapes() || !Serializer.SaveSceneToFile(*Scene, Path))
	{
		return false;
	}
	ScenePath = Path;
	SavedVersion = Current.Version;
	return true;
}
