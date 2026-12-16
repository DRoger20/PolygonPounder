#pragma once

#include "Core/Json.h"
#include "Core/Scene.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class FAssetManager;
class FTypeRegistry;

/**
 * Adds prefabs of the project to a scene while it plays, for gameplay code. Each file (a prefab, a scene or a model;
 * see LoadPrefabDocument) is read once, the first time it is spawned.
 */
class FPrefabSpawner
{
public:
	/** Both must outlive the spawner. Problems are logged under LogCategory, which must be a literal. */
	FPrefabSpawner(const FTypeRegistry& InTypes, FAssetManager& InAssets, const char* InLogCategory);

	/**
	 * Adds the entities of the prefab a project relative path names, below Parent if it is given, and returns them, a
	 * root first. None, after logging why, if there is no such prefab; smaller problems are logged as warnings.
	 */
	std::vector<FEntity> Spawn(FScene& Scene, std::string_view Reference, FEntity Parent = NullEntity);

	/** Forgets the files it read, so that changes to them count from now on. */
	void Clear() { Documents.clear(); }

private:
	const FTypeRegistry& Types;
	FAssetManager& Assets;
	const char* LogCategory;
	std::unordered_map<std::string, FJson> Documents;
};
