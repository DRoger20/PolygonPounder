#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/FileCache.h"
#include "Core/LevelLoader.h"
#include "Core/LevelStreaming.h"
#include "Core/ProjectScene.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/System.h"
#include "LogCapture.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

// Reading scenes in the background and streaming them into the one that plays. The assets are text files here, whose
// readers wait for a gate that the test opens, so that a test decides what is there when.

namespace
{
struct FLoaderProject
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_level_loader";
	FTypeRegistry Types;
	FAssetManager Assets{Root};
	std::atomic<bool> bGateOpen = true;
	/** The only file that waits for the gate; empty for all. Others need threads too, and there may be two of them. */
	std::string GatedFile;
	std::atomic<int32> NumReads = 0;
	std::mutex Mutex;
	std::set<std::thread::id> Readers;
	/** The texts of the assets that were finished, by id, and on which thread that was. */
	std::vector<std::string> Textures;
	std::set<std::thread::id> Finishers;
	FEngineLoop Loop;
	std::unique_ptr<FLevelLoader> Loader;

	FLoaderProject()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		RegisterEngineTypes(Types);
		Assets.SetReader(EAssetType::Texture, [this](const std::filesystem::path& File) { return Read(File); });
		Loader = std::make_unique<FLevelLoader>(Types, Assets);
	}
	~FLoaderProject()
	{
		bGateOpen = true;
		Loader.reset();
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FLoaderProject(const FLoaderProject&) = delete;
	FLoaderProject& operator=(const FLoaderProject&) = delete;

	FAssetFinisher Read(const std::filesystem::path& File)
	{
		while (!bGateOpen && (GatedFile.empty() || File.filename() == GatedFile))
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		++NumReads;
		{
			const std::lock_guard<std::mutex> Lock(Mutex);
			Readers.insert(std::this_thread::get_id());
		}
		std::ifstream Stream(File);
		if (!Stream)
		{
			return {};
		}
		return [this, Text = std::string(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>())]()
		{
			Finishers.insert(std::this_thread::get_id());
			Textures.push_back(Text);
			return static_cast<uint32>(Textures.size() - 1);
		};
	}

	void Write(const std::string& File, const std::string& Text) const
	{
		std::filesystem::create_directories((Root / File).parent_path());
		std::ofstream(Root / File) << Text;
	}

	/** A scene with an entity for each texture, which is named after it. */
	void WriteScene(const std::string& File, const std::vector<std::string>& Images, const std::string& More = {}) const
	{
		std::string Entities;
		for (const std::string& Image : Images)
		{
			Write(Image, "This is " + Image);
			Entities += std::string(Entities.empty() ? "" : ", ") + R"({ "Name": ")" + Image +
						R"(", "Components": { "MeshRenderer": { "Texture": ")" + Image + R"(" } } })";
		}
		Entities += !Entities.empty() && !More.empty() ? ", " + More : More;
		Write(File, R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [)" + Entities + "] }");
	}

	/** Takes what there is until something holds, for a few seconds at most. */
	template <typename TCondition>
	bool UpdateUntil(const TCondition& Condition)
	{
		const auto Start = std::chrono::steady_clock::now();
		while (!Condition())
		{
			if (std::chrono::steady_clock::now() - Start > std::chrono::seconds(20))
			{
				return false;
			}
			Loader->Update(0.001);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

	/** Update for a frame, as often as it takes to have something to play. */
	std::optional<FLevelChange> WaitForChange()
	{
		const auto Start = std::chrono::steady_clock::now();
		while (std::chrono::steady_clock::now() - Start < std::chrono::seconds(20))
		{
			if (std::optional<FLevelChange> Change = Loader->Update(Loop))
			{
				return Change;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return std::nullopt;
	}
};
} // namespace

TEST_CASE("What is read from a file is shared while somebody has it, and read again once the file changes")
{
	const std::filesystem::path File = std::filesystem::temp_directory_path() / "pp_file_cache.txt";
	const auto Write = [&File](const std::string& Text, int32 Age)
	{
		std::ofstream(File) << Text;
		std::filesystem::last_write_time(File, std::filesystem::file_time_type::clock::now() - std::chrono::hours(Age));
	};
	std::atomic<int32> NumReads = 0;
	TFileCache<std::string> Cache(
		[&NumReads](const std::filesystem::path& Path) -> std::optional<std::string>
		{
			++NumReads;
			std::ifstream Stream(Path);
			std::string Word;
			return Stream >> Word ? std::optional<std::string>(Word) : std::nullopt;
		});
	Write("One", 3);
	// Many at once wait for the one that reads.
	std::vector<std::thread> Threads;
	std::atomic<int32> NumRight = 0;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Threads.emplace_back(
			[&]()
			{
				const std::shared_ptr<const std::string> Found = Cache.Find(File);
				NumRight += Found != nullptr && *Found == "One" ? 1 : 0;
			});
	}
	for (std::thread& Thread : Threads)
	{
		Thread.join();
	}
	CHECK(NumRight == 8);
	CHECK(NumReads == 1);

	// Who has the old one keeps it.
	const std::shared_ptr<const std::string> Old = Cache.Find(File);
	Write("Two", 2);
	REQUIRE(Cache.Find(File) != nullptr);
	CHECK(*Cache.Find(File) == "Two");
	CHECK(*Old == "One");
	CHECK(NumReads == 2);

	// A failure is not kept, and another file takes the place of the last one.
	CHECK(Cache.Find(File.string() + ".missing") == nullptr);
	CHECK(Cache.Find(File.string() + ".missing") == nullptr);
	CHECK(NumReads == 4);
	REQUIRE(Cache.Find(File) != nullptr);
	CHECK(NumReads == 5);
	std::filesystem::remove(File);
}

TEST_CASE("Assets can be read by one thread and finished by another")
{
	FLoaderProject Project;
	Project.Write("Wood.png", "Oak");
	CHECK(Project.Assets.HasLoader(EAssetType::Texture));
	const std::function<FAssetFinisher()> Task = Project.Assets.MakeReadTask(EAssetType::Texture, "./Wood.png");
	REQUIRE(Task);
	FAssetFinisher Finisher;
	std::thread([&]() { Finisher = Task(); }).join();
	REQUIRE(Finisher);
	CHECK(Project.Assets.Find(EAssetType::Texture, "Wood.png") == InvalidAssetId);
	CHECK(Project.Assets.Finish(EAssetType::Texture, "./Wood.png", Finisher) == 0);
	CHECK(Project.Assets.Find(EAssetType::Texture, "Wood.png") == 0);
	CHECK(Project.Assets.GetAssetPath(EAssetType::Texture, 0) == "Wood.png");
	CHECK(Project.Textures == std::vector<std::string>{"Oak"});

	// Once it is there, there is nothing to read, and finishing it again changes nothing.
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Texture, "Wood.png"));
	CHECK(Project.Assets.Finish(EAssetType::Texture, "Wood.png", Finisher) == 0);
	CHECK(Project.Textures.size() == 1);

	// Nor is there for what has no reader, no part or no place in the project.
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Sound, "Wood.wav"));
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Texture, "Ship.fbx#Wood.png"));
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Texture, "../Wood.png"));
	CHECK(Project.Assets.Finish(EAssetType::Texture, "Stone.png", {}) == InvalidAssetId);

	// Load does both halves, for parts too.
	Project.Assets.SetPartReader(
		EAssetType::Texture,
		[](const std::filesystem::path& File, std::string_view Part) -> FAssetFinisher
		{
			const bool bRight = File.filename() == "Ship.fbx" && Part == "Wood.png";
			return bRight ? []() { return 77u; } : FAssetFinisher();
		},
		[](const std::filesystem::path&) { return std::vector<std::string>{"Wood.png"}; });
	CHECK(Project.Assets.Load(EAssetType::Texture, "Ship.fbx#Wood.png") == 77);
	CHECK(Project.Assets.CanListParts(EAssetType::Texture));
	REQUIRE(Project.Assets.MakeReadTask(EAssetType::Texture, "Ship.fbx#Sail.png"));
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Texture, "Ship.fbx#Sail.png")());

	// A loader in one piece takes the reader's place.
	Project.Assets.SetLoader(EAssetType::Texture, [](const std::filesystem::path&) { return 5u; });
	CHECK_FALSE(Project.Assets.MakeReadTask(EAssetType::Texture, "Stone.png"));
	CHECK(Project.Assets.Load(EAssetType::Texture, "Stone.png") == 5);
}

TEST_CASE("A scene is read in the background with all that it needs, and its progress grows")
{
	FLoaderProject Project;
	Project.Write("Prefabs/Crate.prefab.json",
				  R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
					{ "Id": 0, "Name": "Crate", "Components": { "MeshRenderer": { "Texture": "Crate.png" } } } ] })");
	Project.Write("Crate.png", "Pine");
	Project.WriteScene("Town.scene.json",
					   {"Roof.png", "Wall.png"},
					   R"({ "Name": "Box", "Prefab": "Prefabs/Crate.prefab.json" },
						{ "Name": "Clerk", "Components": { "Script": { "Scripts": [ { "Class": "Clerk", "Fields": {
							"Hat": { "Type": "Asset", "AssetType": "Texture", "Value": "Hat.png" } } } ] } } })");
	Project.Write("Hat.png", "Felt");
	Project.bGateOpen = false;
	CHECK(Project.Loader->GetProgress("Town.scene.json") == 0.0f);
	CHECK_FALSE(Project.Loader->IsPreloaded("Town.scene.json"));
	REQUIRE(Project.Loader->Preload("./Town.scene.json", "Test"));
	// Once is enough.
	REQUIRE(Project.Loader->Preload("Town.scene.json", "Test"));
	REQUIRE(Project.UpdateUntil([&] { return Project.Loader->GetProgress("Town.scene.json") > 0.0f; }));
	// Of its own file and four images, the file is there.
	CHECK(Project.Loader->GetProgress("Town.scene.json") == doctest::Approx(0.2f));
	CHECK_FALSE(Project.Loader->IsPreloaded("Town.scene.json"));
	CHECK_FALSE(Project.Loader->TakeDocument("Town.scene.json").has_value());
	CHECK(Project.Textures.empty());

	Project.bGateOpen = true;
	REQUIRE(Project.UpdateUntil([&] { return Project.Loader->IsPreloaded("Town.scene.json"); }));
	CHECK(Project.Loader->GetProgress("Town.scene.json") == 1.0f);
	CHECK(std::set<std::string>(Project.Textures.begin(), Project.Textures.end()) ==
		  std::set<std::string>{"This is Roof.png", "This is Wall.png", "Pine", "Felt"});
	// Other threads read, and this one finishes.
	CHECK_FALSE(Project.Readers.contains(std::this_thread::get_id()));
	CHECK(Project.Finishers == std::set<std::thread::id>{std::this_thread::get_id()});

	const std::optional<FJson> Document = Project.Loader->TakeDocument("Town.scene.json");
	REQUIRE(Document);
	FScene Scene;
	FScopedLogCapture Log;
	REQUIRE(LoadProjectScene(Scene, {"Town.scene.json", Document}, Project.Types, Project.Assets, "Test"));
	CHECK(Log.Messages.empty());
	CHECK(Project.NumReads == 4);
	CHECK_FALSE(Scene.FindEntityByName("Box").IsNull());
	// It is forgotten then, and read again when it is asked for, with nothing missing.
	CHECK(Project.Loader->GetProgress("Town.scene.json") == 0.0f);
	REQUIRE(Project.Loader->Preload("Town.scene.json", "Test"));
	Project.Loader->Finish("Town.scene.json");
	CHECK(Project.Loader->IsPreloaded("Town.scene.json"));
	CHECK(Project.NumReads == 4);

	// A file that has changed since is no use.
	Project.WriteScene("Town.scene.json", {});
	std::filesystem::last_write_time(Project.Root / "Town.scene.json",
									 std::filesystem::file_time_type::clock::now() + std::chrono::hours(1));
	CHECK_FALSE(Project.Loader->TakeDocument("Town.scene.json").has_value());
}

TEST_CASE("Scenes that share assets read them once, and unusable ones are over at once")
{
	FLoaderProject Project;
	Project.WriteScene("One.scene.json", {"Shared.png", "One.png"});
	Project.WriteScene("Two.scene.json", {"Shared.png", "Two.png"});
	Project.Write("Broken.scene.json", "{ nonsense");
	Project.Write("Other.json", R"({ "Format": "Something" })");
	// What is missing is no reason to wait forever.
	Project.WriteScene("Missing.scene.json", {"Gone.png"});
	std::filesystem::remove(Project.Root / "Gone.png");
	FScopedLogCapture Log;
	for (const char* File :
		 {"One.scene.json", "Two.scene.json", "Broken.scene.json", "Other.json", "Missing.scene.json"})
	{
		CHECK(Project.Loader->Preload(File, "Test"));
	}
	Project.Loader->Finish();
	CHECK(Project.NumReads == 4);
	CHECK(Project.Textures.size() == 3);
	for (const char* File :
		 {"One.scene.json", "Two.scene.json", "Broken.scene.json", "Other.json", "Missing.scene.json"})
	{
		CHECK(Project.Loader->IsPreloaded(File));
	}
	CHECK_FALSE(Project.Loader->TakeDocument("Broken.scene.json").has_value());
	CHECK_FALSE(Project.Loader->TakeDocument("Other.json").has_value());
	CHECK(Project.Loader->TakeDocument("Missing.scene.json").has_value());

	CHECK_FALSE(Project.Loader->Preload("Nowhere.scene.json", "Test"));
	CHECK(Log.Count("Cannot load the scene 'Nowhere.scene.json': the project has no such file") == 1);
	CHECK_FALSE(Project.Loader->Preload("../One.scene.json", "Test"));
	CHECK(Log.Count("it is not a path inside the project") == 1);
	// Nothing to wait for.
	Project.Loader->Finish("Nowhere.scene.json");
	Project.Loader->Finish();
}

TEST_CASE("Assets whose loaders come in one piece are loaded by the main thread, one in an update")
{
	FLoaderProject Project;
	int32 NumLoads = 0;
	Project.Assets.SetLoader(EAssetType::Sound,
							 [&NumLoads](const std::filesystem::path&) { return static_cast<uint32>(NumLoads++); });
	Project.WriteScene("Town.scene.json",
					   {},
					   R"({ "Name": "A", "Components": { "AudioSource": { "Sound": "A.wav" } } },
						{ "Name": "B", "Components": { "AudioSource": { "Sound": "B.wav" } } },
						{ "Name": "C", "Components": { "MeshRenderer": { "Mesh": "Nobody.fbx" } } })");
	REQUIRE(Project.Loader->Preload("Town.scene.json", "Test"));
	// With no time at all, each update does one thing.
	int32 NumLoadsBefore = 0;
	REQUIRE(Project.UpdateUntil(
		[&]
		{
			Project.Loader->Update(0.0);
			const bool bOneAtMost = NumLoads - NumLoadsBefore <= 1;
			NumLoadsBefore = NumLoads;
			Project.Loader->Update(0.0);
			CHECK(bOneAtMost);
			CHECK(NumLoads - NumLoadsBefore <= 1);
			NumLoadsBefore = NumLoads;
			return NumLoads > 0;
		}));
	Project.Loader->Finish();
	CHECK(NumLoads == 2);
	CHECK(Project.Loader->IsPreloaded("Town.scene.json"));
}

TEST_CASE("A loader that goes in the middle of its work waits for the files that are being read")
{
	FLoaderProject Project;
	std::vector<std::string> Images;
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Images.push_back("Image" + std::to_string(Index) + ".png");
	}
	Project.WriteScene("Town.scene.json", Images);
	REQUIRE(Project.Loader->Preload("Town.scene.json", "Test"));
	REQUIRE(Project.UpdateUntil([&] { return Project.Loader->GetProgress("Town.scene.json") > 0.0f; }));
	// What is read waits in memory, so nothing more is read after a while.
	std::this_thread::sleep_for(std::chrono::milliseconds(60));
	CHECK(Project.NumReads < 30);
	Project.Loader.reset();
	CHECK(Project.NumReads < 30);
	CHECK(Project.Textures.size() < 30);
}

TEST_CASE("Without a loading scene, the next scene is there in the frame after it was asked for")
{
	FLoaderProject Project;
	Project.WriteScene("Town.scene.json", {"Roof.png"});
	Project.Loop.SetScenePath("Menu.scene.json");
	CHECK_FALSE(Project.Loader->Update(Project.Loop).has_value());
	CHECK(Project.Loader->GetOpeningProgress() == 1.0f);
	Project.Loop.RequestScene("Town.scene.json");
	std::optional<FLevelChange> Change = Project.Loader->Update(Project.Loop);
	REQUIRE(Change);
	CHECK(Change->Path == "Town.scene.json");
	CHECK(Change->Document.has_value());
	CHECK(Project.Textures.size() == 1);
	CHECK_FALSE(Project.Loader->Update(Project.Loop).has_value());

	// An unusable one comes without a document, so that whoever loads it finds out why.
	Project.Write("Broken.scene.json", "{ nonsense");
	Project.Loop.RequestScene("Broken.scene.json");
	Change = Project.Loader->Update(Project.Loop);
	REQUIRE(Change);
	CHECK(Change->Path == "Broken.scene.json");
	CHECK_FALSE(Change->Document.has_value());

	// Starting the scene anew reads nothing, also if it was never saved.
	Project.Loop.RequestScene("Menu.scene.json");
	Change = Project.Loader->Update(Project.Loop);
	REQUIRE(Change);
	CHECK(Change->Path == "Menu.scene.json");
	Project.Loop.SetScenePath("");
	Project.Loop.RequestScene("");
	Change = Project.Loader->Update(Project.Loop);
	REQUIRE(Change);
	CHECK(Change->Path.empty());
}

TEST_CASE("A loading scene plays until the next one is there, with its progress")
{
	FLoaderProject Project;
	Project.WriteScene("Town.scene.json", {"Roof.png", "Wall.png", "Door.png"});
	Project.Write("Loading.scene.json", "");
	Project.Loader->SetLoadingScene("Loading.scene.json");
	CHECK(Project.Loader->GetLoadingScene() == "Loading.scene.json");
	Project.Loop.SetScenePath("Menu.scene.json");
	Project.GatedFile = "Door.png";
	Project.bGateOpen = false;
	Project.Loop.RequestScene("Town.scene.json");
	std::optional<FLevelChange> Change = Project.WaitForChange();
	REQUIRE(Change);
	CHECK(Change->Path == "Loading.scene.json");
	CHECK_FALSE(Change->Document.has_value());
	CHECK(Project.Loader->GetOpeningProgress() >= 0.25f);
	Project.Loop.SetScenePath(Change->Path);
	// The scene itself, the roof and the wall.
	CHECK(Project.UpdateUntil([&Project]() { return Project.Textures.size() == 2; }));
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		CHECK_FALSE(Project.Loader->Update(Project.Loop).has_value());
	}
	CHECK(Project.Loader->GetOpeningProgress() == doctest::Approx(0.75f));

	SUBCASE("The scene is there")
	{
		Project.bGateOpen = true;
		float Before = 0.0f;
		Change.reset();
		while (!Change)
		{
			Change = Project.WaitForChange();
			CHECK(Project.Loader->GetOpeningProgress() >= Before);
			Before = Project.Loader->GetOpeningProgress();
		}
		CHECK(Change->Path == "Town.scene.json");
		CHECK(Change->Document.has_value());
		CHECK(Project.Loader->GetOpeningProgress() == 1.0f);
		Project.Loop.SetScenePath(Change->Path);

		// All its assets stay, so there is nothing to show a loading scene for another time.
		Project.Loop.RequestScene("Loading.scene.json");
		Change = Project.WaitForChange();
		REQUIRE(Change);
		CHECK(Change->Path == "Loading.scene.json");
		Project.Loop.SetScenePath("Menu.scene.json");
		Project.Loop.RequestScene("Town.scene.json");
		Change = Project.WaitForChange();
		REQUIRE(Change);
		CHECK(Change->Path == "Town.scene.json");
	}
	SUBCASE("The game wants another one meanwhile")
	{
		Project.WriteScene("Village.scene.json", {});
		Project.Loop.RequestScene("Village.scene.json");
		Change = Project.WaitForChange();
		REQUIRE(Change);
		CHECK(Change->Path == "Village.scene.json");
		Project.bGateOpen = true;
		Project.Loader->Finish();
		Project.Loop.SetScenePath("Village.scene.json");
		CHECK_FALSE(Project.Loader->Update(Project.Loop).has_value());
	}
	SUBCASE("The loading scene cannot be played: it is asked for once")
	{
		Project.Loop.SetScenePath("Menu.scene.json");
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			CHECK_FALSE(Project.Loader->Update(Project.Loop).has_value());
		}
		Project.bGateOpen = true;
		Change = Project.WaitForChange();
		REQUIRE(Change);
		CHECK(Change->Path == "Town.scene.json");
	}
	SUBCASE("The scene is unusable: the game goes on without having seen the loading scene")
	{
		Project.Loop.SetScenePath("Menu.scene.json");
		Project.Write("Broken.scene.json", "{ nonsense");
		Project.Loop.RequestScene("Broken.scene.json");
		Change = Project.WaitForChange();
		REQUIRE(Change);
		CHECK(Change->Path == "Broken.scene.json");
		CHECK_FALSE(Change->Document.has_value());
	}
}

namespace
{
/** A scene with a camera that streams others into it. */
struct FStreamingFixture : FLoaderProject
{
	FScene Scene;
	FEntity Camera;
	FLevelStreamingSystem* System = nullptr;

	FStreamingFixture()
	{
		Camera = Scene.CreateEntity("Camera");
		Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
		Loop.AddSystem(std::make_unique<FLevelStreamingSystem>(Types, Assets, *Loader));
	}

	FEntity AddPiece(const std::string& File, float Distance)
	{
		const FEntity Entity = Scene.CreateEntity(File);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = glm::vec3(50.0f, 0.0f, 0.0f);
		FLevelStreamingComponent& Streaming = Scene.GetRegistry().AddComponent<FLevelStreamingComponent>(Entity);
		Streaming.Scene = File;
		Streaming.LoadDistance = Distance;
		return Entity;
	}

	FLevelStreamingComponent& Get(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FLevelStreamingComponent>(Entity);
	}

	void MoveCamera(float X) { Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position.x = X; }

	/** A frame in which all is there that was asked for before it. */
	void Tick()
	{
		Loader->Finish();
		Loop.Tick(Scene, 1.0 / 60.0);
	}

	bool IsThere(const std::string& Name) const { return !Scene.FindEntityByName(Name).IsNull(); }
};
} // namespace

TEST_CASE("Another scene is part of the one that plays while the camera is near it")
{
	FStreamingFixture Fixture;
	Fixture.WriteScene("Town.scene.json", {"Roof.png", "Wall.png"});
	const FEntity Town = Fixture.AddPiece("Town.scene.json", 30.0f);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Fixture.Tick();
	}
	CHECK_FALSE(Fixture.IsThere("Roof.png"));
	CHECK(Fixture.NumReads == 0);
	CHECK_FALSE(Fixture.Get(Town).bLoaded);

	// The frame that wants it does not wait for it.
	Fixture.bGateOpen = false;
	Fixture.MoveCamera(25.0f);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Fixture.Loop.Tick(Fixture.Scene, 1.0 / 60.0);
		Fixture.Loader->Update(0.001);
	}
	CHECK_FALSE(Fixture.IsThere("Roof.png"));
	Fixture.bGateOpen = true;
	Fixture.Tick();
	REQUIRE(Fixture.IsThere("Roof.png"));
	CHECK(Fixture.Get(Town).bLoaded);
	const FEntity Roof = Fixture.Scene.FindEntityByName("Roof.png");
	CHECK(Fixture.Scene.GetParent(Roof) == Town);
	CHECK(Fixture.Scene.GetWorldMatrix(Roof)[3].x == 50.0f);

	// It stays a little longer than it takes to come, and what the game moved elsewhere stays for good.
	Fixture.MoveCamera(16.0f);
	Fixture.Tick();
	CHECK(Fixture.IsThere("Roof.png"));
	Fixture.Scene.SetParent(Fixture.Scene.FindEntityByName("Wall.png"), NullEntity);
	Fixture.MoveCamera(13.0f);
	Fixture.Tick();
	CHECK_FALSE(Fixture.IsThere("Roof.png"));
	CHECK(Fixture.IsThere("Wall.png"));
	CHECK_FALSE(Fixture.Get(Town).bLoaded);

	// Its images are still there when it comes again.
	Fixture.MoveCamera(30.0f);
	Fixture.Tick();
	Fixture.Tick();
	CHECK(Fixture.IsThere("Roof.png"));
	CHECK(Fixture.NumReads == 2);

	// Another scene takes its place.
	Fixture.WriteScene("Village.scene.json", {"Hut.png"});
	Fixture.Get(Town).Scene = "Village.scene.json";
	Fixture.Tick();
	CHECK_FALSE(Fixture.IsThere("Roof.png"));
	Fixture.Tick();
	CHECK(Fixture.IsThere("Hut.png"));
	// It goes with its component.
	Fixture.Scene.GetRegistry().RemoveComponent<FLevelStreamingComponent>(Town);
	Fixture.Tick();
	CHECK_FALSE(Fixture.IsThere("Hut.png"));
}

TEST_CASE("Scenes that should be loaded are there in the first frame, with those in them, or when the game says so")
{
	FStreamingFixture Fixture;
	Fixture.WriteScene("Cellar.scene.json", {"Barrel.png"});
	Fixture.WriteScene("House.scene.json",
					   {"Table.png"},
					   R"({ "Name": "Below", "Components": { "LevelStreaming": {
						"Scene": "Cellar.scene.json", "LoadDistance": 0, "ShouldBeLoaded": true } } })");
	Fixture.WriteScene("Garden.scene.json", {"Tree.png"});
	const FEntity House = Fixture.AddPiece("House.scene.json", 0.0f);
	Fixture.Get(House).bShouldBeLoaded = true;
	const FEntity Garden = Fixture.AddPiece("Garden.scene.json", 0.0f);

	// Preloading a scene that has them in it from the start reads them too.
	Fixture.WriteScene("World.scene.json",
					   {},
					   R"({ "Name": "House", "Components": { "LevelStreaming": {
						"Scene": "House.scene.json", "ShouldBeLoaded": true } } },
						{ "Name": "Garden", "Components": { "LevelStreaming": { "Scene": "Garden.scene.json" } } })");
	REQUIRE(Fixture.Loader->Preload("World.scene.json", "Test"));
	Fixture.Loader->Finish("World.scene.json");
	CHECK(Fixture.NumReads == 2);

	Fixture.Loop.Tick(Fixture.Scene, 1.0 / 60.0);
	CHECK(Fixture.IsThere("Table.png"));
	CHECK(Fixture.IsThere("Barrel.png"));
	CHECK_FALSE(Fixture.IsThere("Tree.png"));
	CHECK(Fixture.NumReads == 2);
	Fixture.Get(Garden).bShouldBeLoaded = true;
	Fixture.Tick();
	Fixture.Tick();
	CHECK(Fixture.IsThere("Tree.png"));
	// What is in the house goes with it.
	Fixture.Get(House).bShouldBeLoaded = false;
	Fixture.Tick();
	Fixture.Tick();
	CHECK_FALSE(Fixture.IsThere("Table.png"));
	CHECK_FALSE(Fixture.IsThere("Barrel.png"));
	CHECK(Fixture.IsThere("Tree.png"));
}

TEST_CASE("Scenes that cannot be streamed are reported once")
{
	FStreamingFixture Fixture;
	FScopedLogCapture Log;
	SUBCASE("There is none")
	{
		const FEntity Piece = Fixture.AddPiece("Nowhere.scene.json", 1000.0f);
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Fixture.Tick();
		}
		CHECK(Log.Count("Cannot load the scene 'Nowhere.scene.json': the project has no such file") == 1);
		// Another one may be usable.
		Fixture.WriteScene("Town.scene.json", {"Roof.png"});
		Fixture.Get(Piece).Scene = "Town.scene.json";
		Fixture.Tick();
		Fixture.Tick();
		CHECK(Fixture.IsThere("Roof.png"));
	}
	SUBCASE("It is broken")
	{
		Fixture.Write("Broken.scene.json", "{ nonsense");
		Fixture.AddPiece("Broken.scene.json", 1000.0f);
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Fixture.Tick();
		}
		CHECK(Log.Count("Cannot load the scene Broken.scene.json: ") == 1);
	}
	SUBCASE("It is in itself")
	{
		Fixture.WriteScene("Mirror.scene.json",
						   {"Glass.png"},
						   R"({ "Name": "Again", "Components": { "LevelStreaming": {
							"Scene": "./Mirror.scene.json", "ShouldBeLoaded": true } } })");
		Fixture.Get(Fixture.AddPiece("Mirror.scene.json", 0.0f)).bShouldBeLoaded = true;
		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			Fixture.Tick();
		}
		CHECK(Log.Count("The scene './Mirror.scene.json' cannot be streamed into itself") == 1);
		CHECK(Fixture.IsThere("Glass.png"));
	}
	SUBCASE("It is not named yet, or there is no camera")
	{
		Fixture.AddPiece("", 1000.0f);
		Fixture.WriteScene("Town.scene.json", {"Roof.png"});
		Fixture.AddPiece("Town.scene.json", 1000.0f);
		Fixture.Scene.DestroyEntity(Fixture.Camera);
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Fixture.Tick();
		}
		CHECK_FALSE(Fixture.IsThere("Roof.png"));
		CHECK(Log.Messages.empty());
	}
}

TEST_CASE("Progress bars of a loading scene show how much is there")
{
	FStreamingFixture Fixture;
	const FEntity Bar = Fixture.Scene.CreateEntity("Bar");
	const FEntity Health = Fixture.Scene.CreateEntity("Health");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.AddComponent<FProgressBarComponent>(Bar).bShowsLoading = true;
	Registry.AddComponent<FProgressBarComponent>(Health).Percent = 0.7f;
	Fixture.Tick();
	CHECK(Registry.GetComponent<FProgressBarComponent>(Bar).Percent == 1.0f);

	Fixture.WriteScene("Town.scene.json", {"Roof.png"});
	Fixture.Write("Loading.scene.json", "");
	Fixture.Loader->SetLoadingScene("Loading.scene.json");
	Fixture.bGateOpen = false;
	Fixture.Loop.RequestScene("Town.scene.json");
	REQUIRE(Fixture.WaitForChange());
	Fixture.Loop.SetScenePath("Loading.scene.json");
	CHECK_FALSE(Fixture.Loader->Update(Fixture.Loop).has_value());
	// Not Finish, for which the gate is closed.
	Fixture.Loop.Tick(Fixture.Scene, 1.0 / 60.0);
	CHECK(Registry.GetComponent<FProgressBarComponent>(Bar).Percent == doctest::Approx(0.5f));
	CHECK(Registry.GetComponent<FProgressBarComponent>(Health).Percent == 0.7f);
}
