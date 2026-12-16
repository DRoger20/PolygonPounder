#include "Core/PrefabSpawner.h"

#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Prefab.h"
#include "Core/SceneSerializer.h"

#include <algorithm>
#include <optional>
#include <utility>

FPrefabSpawner::FPrefabSpawner(const FTypeRegistry& InTypes, FAssetManager& InAssets, const char* InLogCategory)
	: Types(InTypes), Assets(InAssets), LogCategory(InLogCategory)
{
}

std::vector<FEntity> FPrefabSpawner::Spawn(FScene& Scene, std::string_view Reference, FEntity Parent)
{
	const auto Fail = [this](std::string_view Name, const std::string& Reason)
	{
		FLog::Logf(ELogVerbosity::Error,
				   LogCategory,
				   "Cannot instantiate '%s': %s",
				   std::string(Name).c_str(),
				   Reason.c_str());
		return std::vector<FEntity>();
	};
	const auto Warn = [this](const std::string& Name, const std::vector<std::string>& Warnings)
	{
		for (const std::string& Warning : Warnings)
		{
			FLog::Logf(ELogVerbosity::Warning, LogCategory, "Prefab '%s': %s", Name.c_str(), Warning.c_str());
		}
	};

	const std::optional<std::string> Name = FAssetManager::NormalizeReference(Reference);
	if (!Name)
	{
		return Fail(Reference, "it is not a path inside the project");
	}
	auto Document = Documents.find(*Name);
	if (Document == Documents.end())
	{
		FPrefabDocumentResult Loaded =
			LoadPrefabDocument(Assets.GetProjectRoot(), Assets.GetProjectRoot() / PathFromUtf8(*Name));
		Warn(*Name, Loaded.Warnings);
		if (!Loaded.Document)
		{
			return Fail(*Name, Loaded.Error);
		}
		Document = Documents.emplace(*Name, std::move(*Loaded.Document)).first;
	}

	FSceneLoadResult Result = FSceneSerializer(Types, &Assets).Load(Scene, Document->second, Parent);
	Warn(*Name, Result.Warnings);
	if (!Result.bSuccess)
	{
		return Fail(*Name, Result.Error);
	}
	if (Result.Roots.empty())
	{
		return Fail(*Name, "it has no entities");
	}
	// Documents written by hand may start with a child.
	std::iter_swap(Result.Entities.begin(),
				   std::find(Result.Entities.begin(), Result.Entities.end(), Result.Roots.front()));
	return std::move(Result.Entities);
}
