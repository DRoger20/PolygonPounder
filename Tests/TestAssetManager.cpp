#include <doctest/doctest.h>

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"

#include <string>
#include <vector>

namespace
{
/** A loader that hands out ids starting at Base and records every file it was asked for. */
struct FFakeLoader
{
	uint32 NextId = 100;
	bool bFail = false;
	std::vector<std::filesystem::path> Requests;

	FAssetLoader Make()
	{
		return [this](const std::filesystem::path& File) -> uint32
		{
			Requests.push_back(File);
			return bFail ? InvalidAssetId : NextId++;
		};
	}
};

/** Silences and counts warnings for the lifetime of the object. */
struct FWarningCounter
{
	int32 Count = 0;

	FWarningCounter()
	{
		FLog::SetSink(
			[this](ELogVerbosity Verbosity, const char*, const std::string&)
			{
				if (Verbosity <= ELogVerbosity::Warning)
				{
					++Count;
				}
			});
	}

	~FWarningCounter() { FLog::SetSink(nullptr); }

	FWarningCounter(const FWarningCounter&) = delete;
	FWarningCounter& operator=(const FWarningCounter&) = delete;
};
} // namespace

TEST_CASE("Asset references normalise to forward slash project relative paths")
{
	CHECK(FAssetManager::NormalizeReference("Textures/Wood.png") == "Textures/Wood.png");
	CHECK(FAssetManager::NormalizeReference("Textures\\Wood.png") == "Textures/Wood.png");
	CHECK(FAssetManager::NormalizeReference("./Textures//Wood.png") == "Textures/Wood.png");
	CHECK(FAssetManager::NormalizeReference("Textures/Old/../Wood.png") == "Textures/Wood.png");
	CHECK(FAssetManager::NormalizeReference("Textures/./") == "Textures");
	CHECK(FAssetManager::NormalizeReference("Wood.png") == "Wood.png");
}

TEST_CASE("Asset references that could leave the project are refused")
{
	const std::vector<std::string> Refused = {
		"",
		".",
		"./",
		"/etc/passwd",
		"\\Windows\\System32",
		"\\\\server\\share\\file",
		"C:/Windows/win.ini",
		"C:Wood.png",
		"Textures/Wood.png:stream",
		"../secret.txt",
		"Textures/../../secret.txt",
		"builtin:Cube",
		std::string("Wood\0.png", 9),
	};
	for (const std::string& Reference : Refused)
	{
		CAPTURE(Reference);
		CHECK_FALSE(FAssetManager::NormalizeReference(Reference).has_value());
	}
}

TEST_CASE("Assets load once per reference and map back to their reference")
{
	const std::filesystem::path Root = std::filesystem::path("Project") / "Root";
	FAssetManager Assets(Root);
	CHECK(Assets.GetProjectRoot() == Root);
	FFakeLoader Loader;
	CHECK_FALSE(Assets.HasLoader(EAssetType::Texture));
	Assets.SetLoader(EAssetType::Texture, Loader.Make());
	CHECK(Assets.HasLoader(EAssetType::Texture));

	const uint32 Wood = Assets.Load(EAssetType::Texture, "Textures/Wood.png");
	CHECK(Wood == 100);
	REQUIRE(Loader.Requests.size() == 1);
	CHECK(Loader.Requests[0] == Root / "Textures" / "Wood.png");

	// Equivalent spellings hit the cache.
	CHECK(Assets.Load(EAssetType::Texture, "Textures/Wood.png") == Wood);
	CHECK(Assets.Load(EAssetType::Texture, "Textures\\Wood.png") == Wood);
	CHECK(Assets.Load(EAssetType::Texture, "./Textures/Wood.png") == Wood);
	CHECK(Loader.Requests.size() == 1);
	CHECK(Assets.GetAssetPath(EAssetType::Texture, Wood) == "Textures/Wood.png");
	CHECK(Assets.Find(EAssetType::Texture, "Textures\\Wood.png") == Wood);

	CHECK(Assets.Load(EAssetType::Texture, "Textures/Stone.png") == 101);
	CHECK(Assets.GetNumAssets(EAssetType::Texture) == 2);
	CHECK(Assets.GetAssetPath(EAssetType::Texture, 999).empty());

	// Asset types are separate namespaces.
	CHECK(Assets.GetAssetPath(EAssetType::Sound, Wood).empty());
	CHECK(Assets.Find(EAssetType::Sound, "Textures/Wood.png") == InvalidAssetId);
	CHECK(Assets.GetNumAssets(EAssetType::Sound) == 0);
}

TEST_CASE("Failed and refused asset loads are reported and not remembered")
{
	FAssetManager Assets("Project");
	FFakeLoader Loader;
	Assets.SetLoader(EAssetType::Sound, Loader.Make());
	FWarningCounter Warnings;

	Loader.bFail = true;
	CHECK(Assets.Load(EAssetType::Sound, "Sounds/Jump.wav") == InvalidAssetId);
	CHECK(Warnings.Count == 1);
	Loader.bFail = false;
	CHECK(Assets.Load(EAssetType::Sound, "Sounds/Jump.wav") == 100);
	CHECK(Loader.Requests.size() == 2);

	// Refused references never reach the loader.
	CHECK(Assets.Load(EAssetType::Sound, "../../etc/passwd") == InvalidAssetId);
	CHECK(Assets.Load(EAssetType::Sound, "/etc/passwd") == InvalidAssetId);
	CHECK(Loader.Requests.size() == 2);
	CHECK(Warnings.Count == 3);

	// A type without a loader cannot load anything.
	CHECK(Assets.Load(EAssetType::Mesh, "Meshes/Crate.fbx") == InvalidAssetId);
	CHECK(Warnings.Count == 4);
	CHECK(Assets.Find(EAssetType::Mesh, "../nope") == InvalidAssetId);
}

TEST_CASE("Assets created in code can be registered under a reference")
{
	FAssetManager Assets("Project");
	CHECK(Assets.Register(EAssetType::Mesh, "builtin:Cube", 7));
	CHECK(Assets.Register(EAssetType::Mesh, "builtin:Cube", 7));
	CHECK(Assets.Find(EAssetType::Mesh, "builtin:Cube") == 7);
	CHECK(Assets.Load(EAssetType::Mesh, "builtin:Cube") == 7);
	CHECK(Assets.GetAssetPath(EAssetType::Mesh, 7) == "builtin:Cube");

	CHECK_FALSE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 8));
	CHECK_FALSE(Assets.Register(EAssetType::Mesh, "builtin:Box", 7));
	CHECK_FALSE(Assets.Register(EAssetType::Mesh, "", 9));
	CHECK_FALSE(Assets.Register(EAssetType::Mesh, "builtin:Nothing", InvalidAssetId));
	CHECK(Assets.GetNumAssets(EAssetType::Mesh) == 1);

	// The same reference may name different assets of different types.
	CHECK(Assets.Register(EAssetType::Texture, "builtin:Cube", 8));
}

TEST_CASE("Scenes saved through the asset manager reload with the ids of a new run")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);

	FJson Saved;
	{
		FAssetManager Assets("Project");
		FFakeLoader Loader;
		Assets.SetLoader(EAssetType::Texture, Loader.Make());
		REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 1));

		FScene Scene;
		const FEntity Crate = Scene.CreateEntity("Crate");
		FMeshRendererComponent& Mesh = Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Crate);
		Mesh.MeshId = Assets.Load(EAssetType::Mesh, "builtin:Cube");
		Mesh.TextureId = Assets.Load(EAssetType::Texture, "Textures\\Wood.png");
		Saved = FSceneSerializer(Types, &Assets).SaveScene(Scene);
	}
	const FJson& MeshJson = Saved["Entities"][0]["Components"]["MeshRenderer"];
	CHECK(MeshJson["Mesh"] == "builtin:Cube");
	CHECK(MeshJson["Texture"] == "Textures/Wood.png");

	// A later run hands out different ids for the same assets.
	FAssetManager Assets("Project");
	FFakeLoader Loader;
	Loader.NextId = 500;
	Assets.SetLoader(EAssetType::Texture, Loader.Make());
	REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 42));

	FScene Loaded;
	const FSceneLoadResult Result = FSceneSerializer(Types, &Assets).Load(Loaded, Saved);
	REQUIRE(Result.bSuccess);
	CHECK(Result.Warnings.empty());
	const FMeshRendererComponent& Mesh = Loaded.GetRegistry().GetComponent<FMeshRendererComponent>(Result.Entities[0]);
	CHECK(Mesh.MeshId == 42);
	CHECK(Mesh.TextureId == 500);
	REQUIRE(Loader.Requests.size() == 1);
	CHECK(Loader.Requests[0] == std::filesystem::path("Project") / "Textures" / "Wood.png");
}
