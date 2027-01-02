#include "Editor/EditorGameplay.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/ProjectFiles.h"
#include "Gameplay/GameModeBase.h"

#include <system_error>
#include <utility>

namespace
{
bool Exists(const std::filesystem::path& File)
{
	std::error_code Error;
	return std::filesystem::exists(File, Error);
}
} // namespace

FEditorGameplay::FEditorGameplay() : ClassNames(Host.GetClasses().GetPlaceableClasses()) {}

void FEditorGameplay::SetModule(std::filesystem::path File)
{
	ModuleFile = std::move(File);
	Watcher = FFileWatcher(HasModule() ? std::vector{ModuleFile} : std::vector<std::filesystem::path>{});
	if (!HasModule())
	{
		return;
	}
	if (Exists(ModuleFile))
	{
		LoadModule();
	}
	else
	{
		PP_LOG(Editor, Log, "The C++ code is not compiled yet: Compile (Ctrl+B) compiles it");
	}
}

bool FEditorGameplay::LoadModule()
{
	bReloadWhenStopped = false;
	// The file as it is now is the one loaded, so its change is not reported again.
	Watcher.Reset();
	if (!Host.LoadModule(ModuleFile))
	{
		return false;
	}
	OnClassesChanged();
	PP_LOG(Editor, Log, "Loaded the C++ code, %s", PathToUtf8(ModuleFile.filename()).c_str());
	return true;
}

void FEditorGameplay::OnClassesChanged()
{
	++ClassesVersion;
	Descriptions.clear();
	ClassNames = Host.GetClasses().GetPlaceableClasses();
}

void FEditorGameplay::SetBlueprints(std::filesystem::path InProjectRoot,
									const FTypeRegistry& InTypes,
									FAssetManager& InAssets)
{
	ProjectRoot = std::move(InProjectRoot);
	Types = &InTypes;
	Assets = &InAssets;
	LoadBlueprints();
}

void FEditorGameplay::LoadBlueprints()
{
	bReadBlueprintsWhenStopped = false;
	// Before they are read, so that what changes meanwhile is read again.
	BlueprintTimes = ReadBlueprintTimes(ListProjectFiles(ProjectRoot, {BlueprintFileSuffix}));
	Host.LoadBlueprints(ProjectRoot, *Types, *Assets);
	OnClassesChanged();
}

FEditorGameplay::FFileTimes FEditorGameplay::ReadBlueprintTimes(const std::vector<std::string>& Files) const
{
	FFileTimes Times;
	for (const std::string& File : Files)
	{
		std::error_code Error;
		const std::filesystem::file_time_type Time =
			std::filesystem::last_write_time(ProjectRoot / PathFromUtf8(File), Error);
		Times.emplace_back(File, Error ? std::filesystem::file_time_type::min() : Time);
	}
	return Times;
}

bool FEditorGameplay::RefreshBlueprints(bool bPlaying, bool bSearch)
{
	if (Types == nullptr)
	{
		return false;
	}
	std::vector<std::string> Files;
	if (bSearch)
	{
		Files = ListProjectFiles(ProjectRoot, {BlueprintFileSuffix});
	}
	else
	{
		for (const auto& [File, Time] : BlueprintTimes)
		{
			Files.push_back(File);
		}
	}
	FFileTimes Times = ReadBlueprintTimes(Files);
	if (Times == BlueprintTimes)
	{
		return false;
	}
	LoadBlueprints(bPlaying, std::move(Times));
	return true;
}

void FEditorGameplay::ReloadBlueprints(bool bPlaying)
{
	if (Types != nullptr)
	{
		LoadBlueprints(bPlaying, ReadBlueprintTimes(ListProjectFiles(ProjectRoot, {BlueprintFileSuffix})));
	}
}

void FEditorGameplay::LoadBlueprints(bool bPlaying, FFileTimes Times)
{
	if (!bPlaying)
	{
		LoadBlueprints();
		return;
	}
	BlueprintTimes = std::move(Times);
	bReadBlueprintsWhenStopped = true;
	PP_LOG(Editor, Log, "The game goes on with the Blueprints it started with; what changed is there when it stops");
}

void FEditorGameplay::OnPlayStopped()
{
	if (bReloadWhenStopped)
	{
		LoadModule();
	}
	if (bReadBlueprintsWhenStopped)
	{
		LoadBlueprints();
	}
}

const std::vector<FScriptField>* FEditorGameplay::DescribeScript(std::string_view ClassName)
{
	auto Found = Descriptions.find(ClassName);
	if (Found == Descriptions.end())
	{
		Found = Descriptions.emplace(std::string(ClassName), Host.GetClasses().Describe(ClassName)).first;
	}
	return Found->second ? &*Found->second : nullptr;
}

const std::vector<std::string>& FEditorGameplay::GetScriptClasses()
{
	return ClassNames;
}

std::vector<std::string> FEditorGameplay::GetGameModes()
{
	return Host.GetClasses().GetNamesOf(AGameModeBase::StaticClass());
}

bool FEditorGameplay::ReloadScripts(FScene* PlayScene)
{
	if (!HasModule())
	{
		return true;
	}
	if (PlayScene != nullptr)
	{
		bReloadWhenStopped = true;
		Watcher.Reset();
		PP_LOG(Editor, Log, "The game goes on with the C++ code it started with; the new code is loaded when it stops");
		return true;
	}
	return LoadModule();
}

bool FEditorGameplay::HaveScriptsChanged()
{
	// A file that went away is no news to act on: what is loaded stays.
	return HasModule() && Watcher.Poll() && Exists(ModuleFile);
}

std::vector<FScriptEntry> FEditorGameplay::GetLiveScripts(FScene& Scene, FEntity Entity)
{
	(void)Scene;
	const UWorld* World = Host.GetWorld();
	return World != nullptr ? World->GetLiveClasses(Entity) : std::vector<FScriptEntry>{};
}
