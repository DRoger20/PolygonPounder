#include "Core/PrefabLibrary.h"

#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/SceneSerializer.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace
{
std::filesystem::file_time_type GetFileTime(const std::filesystem::path& File)
{
	std::error_code Error;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
	return Error ? std::filesystem::file_time_type{} : Time;
}
} // namespace

FEntity FindPrefabInstance(const FScene& Scene, FEntity Entity)
{
	const FPrefabLinksComponent* const Links = Scene.GetRegistry().FindComponent<FPrefabLinksComponent>(Entity);
	if (Links != nullptr)
	{
		for (const FPrefabLink& Link : Links->Links)
		{
			// The outermost may have been destroyed around a part that was moved out of it.
			if (Scene.GetRegistry().HasComponent<FPrefabLinksComponent>(Link.Instance))
			{
				return Link.Instance;
			}
		}
	}
	return NullEntity;
}

std::string GetPrefabOf(const FScene& Scene, FEntity Entity)
{
	const FPrefabLinksComponent* const Links =
		Scene.GetRegistry().FindComponent<FPrefabLinksComponent>(FindPrefabInstance(Scene, Entity));
	if (Links != nullptr)
	{
		const auto Own = std::find_if(
			Links->Links.begin(), Links->Links.end(), [](const FPrefabLink& Link) { return !Link.Prefab.empty(); });
		return Own != Links->Links.end() ? Own->Prefab : std::string();
	}
	return {};
}

bool BreakPrefabLink(FScene& Scene, FEntity Instance)
{
	if (Instance.IsNull() || FindPrefabInstance(Scene, Instance) != Instance)
	{
		return false;
	}
	std::vector<FEntity> Plain;
	Scene.GetRegistry().ForEach<FPrefabLinksComponent>(
		[&](FEntity Entity, FPrefabLinksComponent& Links)
		{
			// Of two links to the same instance, of a variant, the second is that to what it is a variant of.
			const auto Found = std::find_if(Links.Links.begin(),
											Links.Links.end(),
											[Instance](const FPrefabLink& Link) { return Link.Instance == Instance; });
			if (Found != Links.Links.end())
			{
				Links.Links.erase(Links.Links.begin(), Found + 1);
				Links.Kept.reset();
			}
			if (Links.Links.empty())
			{
				Plain.push_back(Entity);
			}
		});
	for (const FEntity Entity : Plain)
	{
		Scene.GetRegistry().RemoveComponent<FPrefabLinksComponent>(Entity);
	}
	return true;
}

void AssignDocumentIds(FScene& Scene)
{
	FRegistry& Registry = Scene.GetRegistry();
	for (const FEntity Entity : Scene.GetSubtrees(Scene.GetRoots()))
	{
		const FEntity Instance = FindPrefabInstance(Scene, Entity);
		if (!Registry.HasComponent<FDocumentIdComponent>(Entity) && (Instance.IsNull() || Instance == Entity))
		{
			Registry.AddComponent<FDocumentIdComponent>(Entity, FDocumentIdComponent{Scene.GetNextDocumentId()});
			Scene.SetNextDocumentId(Scene.GetNextDocumentId() + 1);
		}
	}
}

FPrefabLibrary::FPrefabLibrary(std::filesystem::path InProjectRoot, IAssetResolver& InAssets)
	: ProjectRoot(std::move(InProjectRoot)), Assets(InAssets)
{
}

std::filesystem::path FPrefabLibrary::GetFile(const std::string& Reference) const
{
	return ProjectRoot / PathFromUtf8(Reference);
}

std::optional<std::string> FPrefabLibrary::GetReference(const std::filesystem::path& File) const
{
	// Never the throwing overloads: absolute() of an empty path throws on some standard libraries.
	std::error_code FileError;
	std::error_code RootError;
	const std::filesystem::path Root =
		ProjectRoot.empty() ? std::filesystem::path() : std::filesystem::absolute(ProjectRoot, RootError);
	const std::filesystem::path Absolute = std::filesystem::absolute(File, FileError);
	const std::filesystem::path Relative =
		Root.empty() || FileError || RootError
			? std::filesystem::path()
			: Absolute.lexically_normal().lexically_relative(Root.lexically_normal());
	const std::optional<std::string> Reference =
		Relative.empty() ? std::nullopt : FAssetManager::NormalizeReference(PathToUtf8(Relative));
	return Reference && Reference->find('#') == std::string::npos ? Reference : std::nullopt;
}

const FJson* FPrefabLibrary::FindDocument(std::string_view Reference, std::string& OutError)
{
	const std::optional<std::string> Name = FAssetManager::NormalizeReference(Reference);
	if (!Name)
	{
		OutError = "it is not a path inside the project";
		return nullptr;
	}
	if (const auto Found = Prefabs.find(*Name); Found != Prefabs.end())
	{
		return &Found->second.Document;
	}
	// The time first: a file written meanwhile is read again rather than never.
	const std::filesystem::file_time_type Time = GetFileTime(GetFile(*Name));
	std::optional<FJson> Document = LoadJsonFile(GetFile(*Name), &OutError);
	if (!Document)
	{
		Unread.insert_or_assign(*Name, Time);
		return nullptr;
	}
	FPrefab& Prefab = Prefabs[*Name];
	Prefab.Document = std::move(*Document);
	Prefab.Time = Time;
	return &Prefab.Document;
}

const FPrefabBaseline* FPrefabLibrary::FindBaseline(std::string_view Reference, const FTypeRegistry& Types)
{
	std::string Error;
	const std::optional<std::string> Name = FAssetManager::NormalizeReference(Reference);
	if (!Name || FindDocument(*Name, Error) == nullptr)
	{
		return nullptr;
	}
	FPrefab& Prefab = Prefabs.find(*Name)->second;
	if (Prefab.BaselineTypes != &Types)
	{
		Prefab.Baseline = MakeBaseline(Prefab.Document, *Name, Types, Error);
		Prefab.BaselineTypes = &Types;
	}
	return Prefab.Baseline.get();
}

std::unique_ptr<FPrefabBaseline> FPrefabLibrary::MakeBaseline(const FJson& Document,
															  std::string_view Reference,
															  const FTypeRegistry& Types,
															  std::string& OutError)
{
	auto Baseline = std::make_unique<FPrefabBaseline>();
	const FSceneLoadResult Result = FSceneSerializer(Types, &Assets, this)
										.LoadPrefab(Baseline->Scene, Document, Reference, Baseline->bContainsItself);
	if (!Result.bSuccess)
	{
		OutError = Result.Error;
		return nullptr;
	}
	Baseline->Root = Result.Roots.front();
	Baseline->NextId = Baseline->Scene.GetNextDocumentId();
	for (size_t Index = 0; Index < Result.Entities.size(); ++Index)
	{
		const FEntity Entity = Result.Entities[Index];
		const bool bRoot = Entity == Baseline->Root;
		const std::string Part = bRoot ? std::string() : Result.References[Index];
		if (bRoot)
		{
			Baseline->RootId = Baseline->Scene.GetRegistry().GetComponent<FDocumentIdComponent>(Entity).Id;
		}
		else
		{
			Baseline->Entities.push_back(Entity);
			Baseline->Parts.push_back(Part);
		}
		Baseline->EntityByPart.emplace(Part, Entity);
		Baseline->PartByEntity.emplace(Entity, Part);
	}
	return Baseline;
}

bool FPrefabLibrary::HaveFilesChanged() const
{
	// A file that is gone is no change: its prefab stays as it was.
	const auto IsAnother = [this](const std::string& Reference, std::filesystem::file_time_type Before)
	{
		const std::filesystem::file_time_type Time = GetFileTime(GetFile(Reference));
		return Time != std::filesystem::file_time_type{} && Time != Before;
	};
	return std::any_of(Prefabs.begin(),
					   Prefabs.end(),
					   [&](const auto& Prefab) { return IsAnother(Prefab.first, Prefab.second.Time); }) ||
		   std::any_of(
			   Unread.begin(), Unread.end(), [&](const auto& File) { return IsAnother(File.first, File.second); });
}

void FPrefabLibrary::Refresh(const FTypeRegistry& Types)
{
	// They are read again when something asks for them.
	Unread.clear();
	for (auto& [Reference, Prefab] : Prefabs)
	{
		const std::filesystem::file_time_type Time = GetFileTime(GetFile(Reference));
		if (Time == std::filesystem::file_time_type{} || Time == Prefab.Time)
		{
			continue;
		}
		Prefab.Time = Time;
		std::string Error;
		std::optional<FJson> Document = LoadJsonFile(GetFile(Reference), &Error);
		if (Document && MakeBaseline(*Document, Reference, Types, Error) != nullptr)
		{
			Prefab.Document = std::move(*Document);
		}
		else
		{
			PP_LOG(Assets, Warning, "The prefab \"%s\" stays as it was: %s", Reference.c_str(), Error.c_str());
		}
	}
	ForgetBaselines();
}

void FPrefabLibrary::Set(std::string_view Reference, FJson Document)
{
	const std::optional<std::string> Name = FAssetManager::NormalizeReference(Reference);
	if (Name)
	{
		Unread.erase(*Name);
		FPrefab& Prefab = Prefabs[*Name];
		Prefab.Document = std::move(Document);
		Prefab.Time = GetFileTime(GetFile(*Name));
		ForgetBaselines();
	}
}

void FPrefabLibrary::Adopt(FPrefabLibrary&& Other)
{
	for (auto& [Reference, Prefab] : Other.Prefabs)
	{
		if (!Prefabs.contains(Reference))
		{
			// Its baseline has the ids of the other library's assets.
			Prefabs.emplace(Reference, FPrefab{std::move(Prefab.Document), Prefab.Time, nullptr, nullptr});
			Unread.erase(Reference);
		}
	}
	Other.Prefabs.clear();
}

void FPrefabLibrary::ForgetBaselines()
{
	for (auto& [Reference, Prefab] : Prefabs)
	{
		Prefab.Baseline.reset();
		Prefab.BaselineTypes = nullptr;
	}
}
