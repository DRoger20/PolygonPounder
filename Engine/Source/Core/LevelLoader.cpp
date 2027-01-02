#include "Core/LevelLoader.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Prefab.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"
#include "Core/System.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace
{
/** Read but not finished assets wait in memory, decoded: no more files are read while there are as many. */
constexpr size_t MaxWaitingAssets = 16;
/** At least two, so that one large file does not hold up all others. */
constexpr uint32 MinThreads = 2;
constexpr uint32 MaxThreads = 4;

/** What a frame may spend on finishing assets, while a game plays and while a loading scene does. */
constexpr double PlayingBudget = 0.003;
constexpr double LoadingBudget = 0.012;

using FClock = std::chrono::steady_clock;

/** Notes what a document asks for instead of loading it. */
class FAssetCollector final : public IAssetResolver
{
public:
	explicit FAssetCollector(const std::filesystem::path& ProjectRoot) : Prefabs(ProjectRoot, *this) {}

	std::string GetAssetPath(EAssetType, uint32) const override { return {}; }
	uint32 ResolveAssetPath(EAssetType Type, std::string_view Path) override
	{
		if (std::optional<std::string> Reference = FAssetManager::NormalizeReference(Path))
		{
			Assets.insert({Type, std::move(*Reference)});
		}
		// Any valid id, so that there is no warning to make.
		return 0;
	}
	FPrefabLibrary* GetPrefabs() override { return &Prefabs; }

	std::set<FAssetKey> Assets;
	/** For those of Assets that are made of others, which are in there too. */
	std::map<FAssetKey, std::vector<FAssetKey>> Needs;
	FPrefabLibrary Prefabs;
};

/** What is in the file of a scene. */
struct FLevelFile
{
	std::string Reference;
	/** None if the file is unusable. */
	std::optional<FJson> Document;
	std::filesystem::file_time_type Time;
	/** The scenes that its LevelStreaming components have in it from the start. */
	std::vector<std::string> Parts;
	std::unique_ptr<FAssetCollector> Needs;
};

std::filesystem::file_time_type GetFileTime(const std::filesystem::path& File)
{
	std::error_code Error;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
	return Error ? std::filesystem::file_time_type{} : Time;
}

/** Adds the assets that the collected ones are made of. */
void CollectNeeds(const FAssetManager& Assets, FAssetCollector& Collector)
{
	std::vector<FAssetKey> Open(Collector.Assets.begin(), Collector.Assets.end());
	while (!Open.empty())
	{
		const FAssetKey Key = std::move(Open.back());
		Open.pop_back();
		const std::function<std::vector<FAssetKey>()> ListNeeds = Assets.MakeNeedsTask(Key.Type, Key.Reference);
		for (FAssetKey& Need : ListNeeds ? ListNeeds() : std::vector<FAssetKey>())
		{
			if (Collector.Assets.insert(Need).second)
			{
				Open.push_back(Need);
			}
			Collector.Needs[Key].push_back(std::move(Need));
		}
	}
}

FLevelFile ReadLevel(const FTypeRegistry& Types, const FAssetManager& Assets, std::string Reference)
{
	FLevelFile Level;
	const std::filesystem::path& ProjectRoot = Assets.GetProjectRoot();
	const std::filesystem::path File = ProjectRoot / PathFromUtf8(Reference);
	Level.Reference = std::move(Reference);
	// The time first: a file written meanwhile is read again rather than never.
	Level.Time = GetFileTime(File);
	Level.Document = LoadJsonFile(File);
	if (!Level.Document)
	{
		return Level;
	}
	Level.Needs = std::make_unique<FAssetCollector>(ProjectRoot);
	const FSceneSerializer Serializer(Types, Level.Needs.get());
	FScene Scene;
	if (!Serializer.Load(Scene, *Level.Document).bSuccess)
	{
		Level.Document.reset();
		Level.Needs.reset();
		return Level;
	}
	Scene.GetRegistry().ForEach<FLevelStreamingComponent>(
		[&Level](FEntity, const FLevelStreamingComponent& Streaming)
		{
			std::optional<std::string> Part = FAssetManager::NormalizeReference(Streaming.Scene);
			if (Streaming.bShouldBeLoaded && Part)
			{
				Level.Parts.push_back(std::move(*Part));
			}
		});
	CollectNeeds(Assets, *Level.Needs);
	return Level;
}
} // namespace

struct FLevelLoader::FImpl
{
	struct FLevel
	{
		/** False while the file itself is read. */
		bool bRead = false;
		std::optional<FJson> Document;
		std::filesystem::file_time_type Time;
		std::set<FAssetKey> Missing;
		size_t NumAssets = 0;
		/** Other levels that are in this one from the start. */
		std::vector<std::string> Parts;
	};

	struct FReadAsset
	{
		FAssetKey Key;
		FAssetFinisher Finisher;
		/** What has to be finished before. */
		std::vector<FAssetKey> Needs;
	};

	const FTypeRegistry& Types;
	FAssetManager& Assets;
	std::map<std::string, FLevel, std::less<>> Levels;
	/** Assets that some thread reads or will read, or that wait to be finished. */
	std::set<FAssetKey> Reading;
	/** Assets that only the main thread can load. */
	std::deque<FAssetKey> Whole;
	/** Those that were read before all that they need. */
	std::vector<FReadAsset> Waiting;

	std::string LoadingScene;
	/** What the game asked for and is not ready yet. */
	std::optional<std::string> Opening;
	/** The loading scene was returned for it, whether or not it could be played. */
	bool bAskedForLoadingScene = false;
	/** It never goes back, even if the scene turns out to need more than it seemed. */
	float OpeningProgress = 1.0f;

	/** What the threads share with the main one. */
	std::mutex Mutex;
	std::condition_variable WorkAdded;
	std::condition_variable ResultAdded;
	std::deque<std::function<void()>> Work;
	std::deque<FLevelFile> ReadLevels;
	std::deque<FReadAsset> ReadAssets;
	bool bStopping = false;
	std::vector<std::thread> Threads;

	FImpl(const FTypeRegistry& InTypes, FAssetManager& InAssets) : Types(InTypes), Assets(InAssets) {}

	~FImpl()
	{
		{
			const std::lock_guard<std::mutex> Lock(Mutex);
			bStopping = true;
			Work.clear();
		}
		WorkAdded.notify_all();
		for (std::thread& Thread : Threads)
		{
			Thread.join();
		}
	}

	void AddWork(std::function<void()> Task)
	{
		// Games that load nothing in the background have no threads for it.
		if (Threads.empty())
		{
			const uint32 NumThreads =
				std::clamp(std::thread::hardware_concurrency(), MinThreads + 1, MaxThreads + 1) - 1;
			for (uint32 Index = 0; Index < NumThreads; ++Index)
			{
				Threads.emplace_back([this]() { RunWork(); });
			}
		}
		{
			const std::lock_guard<std::mutex> Lock(Mutex);
			Work.push_back(std::move(Task));
		}
		WorkAdded.notify_one();
	}

	void RunWork()
	{
		std::unique_lock<std::mutex> Lock(Mutex);
		for (;;)
		{
			WorkAdded.wait(Lock,
						   [this]() { return bStopping || (!Work.empty() && ReadAssets.size() < MaxWaitingAssets); });
			if (bStopping)
			{
				return;
			}
			const std::function<void()> Task = std::move(Work.front());
			Work.pop_front();
			Lock.unlock();
			Task();
			Lock.lock();
		}
	}

	void BeginLevel(const std::string& Reference)
	{
		Levels[Reference] = FLevel();
		AddWork(
			[this, Reference]()
			{
				FLevelFile Level = ReadLevel(Types, Assets, Reference);
				{
					const std::lock_guard<std::mutex> Lock(Mutex);
					ReadLevels.push_back(std::move(Level));
				}
				ResultAdded.notify_one();
			});
	}

	/** Begins to read what a level needs and nobody has read yet. */
	void TakeLevel(FLevelFile File)
	{
		const auto Found = Levels.find(File.Reference);
		if (Found == Levels.end())
		{
			return;
		}
		FLevel& Level = Found->second;
		Level.bRead = true;
		Level.Document = std::move(File.Document);
		Level.Time = File.Time;
		if (!File.Needs)
		{
			return;
		}
		Level.Parts = std::move(File.Parts);
		Assets.GetPrefabs()->Adopt(std::move(File.Needs->Prefabs));
		Level.NumAssets = File.Needs->Assets.size();

		// All that is read from one file is read by one thread, so that the file is read once.
		struct FTask
		{
			FAssetKey Key;
			std::function<FAssetFinisher()> Read;
			std::vector<FAssetKey> Needs;
		};
		std::map<std::string, std::vector<FTask>> TasksByFile;
		for (const FAssetKey& Key : File.Needs->Assets)
		{
			if (Assets.Find(Key.Type, Key.Reference) != InvalidAssetId)
			{
				continue;
			}
			if (!Reading.contains(Key))
			{
				std::function<FAssetFinisher()> Read = Assets.MakeReadTask(Key.Type, Key.Reference);
				if (Read)
				{
					TasksByFile[Key.Reference.substr(0, Key.Reference.find('#'))].push_back(
						{Key, std::move(Read), std::move(File.Needs->Needs[Key])});
				}
				else if (Assets.HasLoader(Key.Type) && Key.Reference.find('#') == std::string::npos)
				{
					Whole.push_back(Key);
				}
				else
				{
					// Nobody can load it, as the scene's own loading will say.
					continue;
				}
				Reading.insert(Key);
			}
			Level.Missing.insert(Key);
		}
		// A copy, since beginning another one may move this one.
		for (const std::string& Part : std::vector<std::string>(Level.Parts))
		{
			if (!Levels.contains(Part))
			{
				BeginLevel(Part);
			}
		}
		for (auto& [Path, Tasks] : TasksByFile)
		{
			AddWork(
				[this, FileTasks = std::move(Tasks)]()
				{
					// They wait for each other: the first ones keep what the next ones need of the file.
					std::vector<FReadAsset> Results;
					for (const FTask& Task : FileTasks)
					{
						Results.push_back({Task.Key, Task.Read(), Task.Needs});
					}
					{
						const std::lock_guard<std::mutex> Lock(Mutex);
						std::move(Results.begin(), Results.end(), std::back_inserter(ReadAssets));
					}
					ResultAdded.notify_one();
				});
		}
	}

	void TakeAsset(const FAssetKey& Key)
	{
		Reading.erase(Key);
		for (auto& [Path, Level] : Levels)
		{
			Level.Missing.erase(Key);
		}
	}

	void FinishAsset(const FReadAsset& Asset)
	{
		Assets.Finish(Asset.Key.Type, Asset.Key.Reference, Asset.Finisher);
		TakeAsset(Asset.Key);
	}

	/** Whether something that an asset needs is still to come. */
	bool HasToWait(const FReadAsset& Asset) const
	{
		return std::any_of(
			Asset.Needs.begin(), Asset.Needs.end(), [this](const FAssetKey& Need) { return Reading.contains(Need); });
	}

	/** Takes one result; false if there is none. */
	bool TakeResult()
	{
		const auto Ready =
			std::find_if(Waiting.begin(), Waiting.end(), [this](const FReadAsset& Asset) { return !HasToWait(Asset); });
		if (Ready != Waiting.end())
		{
			const FReadAsset Asset = std::move(*Ready);
			Waiting.erase(Ready);
			FinishAsset(Asset);
			return true;
		}
		std::optional<FLevelFile> File;
		std::optional<FReadAsset> Asset;
		{
			const std::lock_guard<std::mutex> Lock(Mutex);
			if (!ReadLevels.empty())
			{
				File = std::move(ReadLevels.front());
				ReadLevels.pop_front();
			}
			else if (!ReadAssets.empty())
			{
				Asset = std::move(ReadAssets.front());
				ReadAssets.pop_front();
			}
		}
		if (File)
		{
			TakeLevel(std::move(*File));
			return true;
		}
		if (Asset)
		{
			WorkAdded.notify_all();
			if (HasToWait(*Asset))
			{
				Waiting.push_back(std::move(*Asset));
			}
			else
			{
				FinishAsset(*Asset);
			}
			return true;
		}
		if (!Whole.empty())
		{
			const FAssetKey Key = std::move(Whole.front());
			Whole.pop_front();
			Assets.Load(Key.Type, Key.Reference);
			TakeAsset(Key);
			return true;
		}
		return false;
	}

	bool IsReading() const
	{
		return !Reading.empty() ||
			   std::any_of(Levels.begin(), Levels.end(), [](const auto& Level) { return !Level.second.bRead; });
	}

	/** How many files and assets a level and its parts need, as far as is known, and how many of them are there. */
	struct FCount
	{
		size_t NumNeeded = 0;
		size_t NumThere = 0;
	};

	FCount Count(std::string_view Reference) const
	{
		FCount Result;
		// Levels can be in each other.
		std::set<std::string, std::less<>> Seen;
		std::vector<std::string> Paths;
		if (std::optional<std::string> Path = FAssetManager::NormalizeReference(Reference))
		{
			Paths.push_back(std::move(*Path));
		}
		while (!Paths.empty())
		{
			const auto Level = Levels.find(Paths.back());
			Paths.pop_back();
			if (Level == Levels.end() || !Seen.insert(Level->first).second)
			{
				continue;
			}
			Result.NumNeeded += 1 + Level->second.NumAssets;
			Result.NumThere += Level->second.bRead ? 1 + Level->second.NumAssets - Level->second.Missing.size() : 0;
			Paths.insert(Paths.end(), Level->second.Parts.begin(), Level->second.Parts.end());
		}
		return Result;
	}

	float GetProgress(std::string_view Reference) const
	{
		const FCount Result = Count(Reference);
		return Result.NumNeeded > 0 ? static_cast<float>(Result.NumThere) / static_cast<float>(Result.NumNeeded) : 0.0f;
	}

	bool IsPreloaded(std::string_view Reference) const
	{
		const FCount Result = Count(Reference);
		return Result.NumNeeded > 0 && Result.NumThere == Result.NumNeeded;
	}

	/** Takes results until bDone says so, waiting for them. */
	void FinishUntil(const std::function<bool()>& IsDone)
	{
		while (!IsDone())
		{
			if (!TakeResult())
			{
				std::unique_lock<std::mutex> Lock(Mutex);
				ResultAdded.wait(Lock, [this]() { return !ReadLevels.empty() || !ReadAssets.empty(); });
			}
		}
	}
};

FLevelLoader::FLevelLoader(const FTypeRegistry& Types, FAssetManager& Assets)
	: Impl(std::make_unique<FImpl>(Types, Assets))
{
}

FLevelLoader::~FLevelLoader() = default;

void FLevelLoader::SetLoadingScene(std::string Path)
{
	Impl->LoadingScene = std::move(Path);
}

const std::string& FLevelLoader::GetLoadingScene() const
{
	return Impl->LoadingScene;
}

bool FLevelLoader::Preload(std::string_view Reference, const char* LogCategory)
{
	const std::optional<std::string> Path = FAssetManager::NormalizeReference(Reference);
	if (Path && Impl->Levels.contains(*Path))
	{
		return true;
	}
	std::error_code Error;
	if (!Path || !std::filesystem::is_regular_file(Impl->Assets.GetProjectRoot() / PathFromUtf8(*Path), Error))
	{
		FLog::Logf(ELogVerbosity::Error,
				   LogCategory,
				   "Cannot load the scene '%s': %s",
				   std::string(Reference).c_str(),
				   Path ? "the project has no such file" : "it is not a path inside the project");
		return false;
	}
	Impl->BeginLevel(*Path);
	return true;
}

float FLevelLoader::GetProgress(std::string_view Reference) const
{
	return Impl->GetProgress(Reference);
}

bool FLevelLoader::IsPreloaded(std::string_view Reference) const
{
	return Impl->IsPreloaded(Reference);
}

std::optional<FJson> FLevelLoader::TakeDocument(std::string_view Reference)
{
	const std::optional<std::string> Path = FAssetManager::NormalizeReference(Reference);
	if (!Path || !IsPreloaded(*Path))
	{
		return std::nullopt;
	}
	const auto Level = Impl->Levels.find(*Path);
	std::optional<FJson> Document = std::move(Level->second.Document);
	const bool bChanged = GetFileTime(Impl->Assets.GetProjectRoot() / PathFromUtf8(*Path)) != Level->second.Time;
	Impl->Levels.erase(Level);
	return bChanged ? std::nullopt : std::move(Document);
}

float FLevelLoader::GetOpeningProgress() const
{
	return Impl->OpeningProgress;
}

void FLevelLoader::Update(double BudgetSeconds)
{
	const FClock::time_point Start = FClock::now();
	while (Impl->TakeResult() && std::chrono::duration<double>(FClock::now() - Start).count() < BudgetSeconds)
	{
	}
}

void FLevelLoader::Finish()
{
	Impl->FinishUntil([this]() { return !Impl->IsReading(); });
}

void FLevelLoader::Finish(std::string_view Reference)
{
	Impl->FinishUntil([this, Reference]() { return Impl->Count(Reference).NumNeeded == 0 || IsPreloaded(Reference); });
}

std::optional<FLevelChange> FLevelLoader::Update(FEngineLoop& Loop)
{
	const bool bShowsLoading = !Impl->LoadingScene.empty() && Loop.GetScenePath() == Impl->LoadingScene;
	if (std::optional<std::string> Requested = Loop.TakeRequestedScene())
	{
		Impl->Opening.reset();
		Impl->OpeningProgress = 1.0f;
		// Nothing is missing of the scene that plays, and the editor has it as it is there, saved or not.
		if (*Requested == Loop.GetScenePath() || *Requested == Impl->LoadingScene || !Preload(*Requested, "Assets"))
		{
			return FLevelChange{std::move(*Requested), std::nullopt};
		}
		if (Impl->LoadingScene.empty())
		{
			Finish(*Requested);
		}
		Impl->Opening = std::move(Requested);
		Impl->bAskedForLoadingScene = false;
		Impl->OpeningProgress = 0.0f;
	}
	Update(bShowsLoading ? LoadingBudget : PlayingBudget);
	if (!Impl->Opening)
	{
		return std::nullopt;
	}
	if (IsPreloaded(*Impl->Opening))
	{
		FLevelChange Change{std::move(*Impl->Opening), std::nullopt};
		Impl->Opening.reset();
		Impl->OpeningProgress = 1.0f;
		Change.Document = TakeDocument(Change.Path);
		return Change;
	}
	Impl->OpeningProgress = std::max(Impl->OpeningProgress, GetProgress(*Impl->Opening));
	// Until the scene's own file is read, the game goes on: if the scene is unusable, it does so for good.
	if (!bShowsLoading && !Impl->bAskedForLoadingScene && Impl->Levels.at(*Impl->Opening).bRead)
	{
		Impl->bAskedForLoadingScene = true;
		return FLevelChange{Impl->LoadingScene, std::nullopt};
	}
	return std::nullopt;
}
