#include "Editor/EditorGameplay.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"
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
	Descriptions.clear();
	ClassNames = Host.GetClasses().GetPlaceableClasses();
	PP_LOG(Editor, Log, "Loaded the C++ code, %s", PathToUtf8(ModuleFile.filename()).c_str());
	return true;
}

void FEditorGameplay::OnPlayStopped()
{
	if (bReloadWhenStopped)
	{
		LoadModule();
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
	std::vector<std::string> Names;
	for (const UClass* Class : Host.GetClasses().GetClasses())
	{
		if (!Class->IsAbstract() && Class->IsChildOf(AGameModeBase::StaticClass()))
		{
			Names.push_back(Class->GetName());
		}
	}
	return Names;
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
