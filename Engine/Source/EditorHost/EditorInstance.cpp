#include "EditorHost/EditorInstance.h"

#include "Core/BuildConfiguration.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Core/SaveGameStore.h"
#include "Runtime/GameSystems.h"
#include "Ui/FileDialog.h"

#if PP_EDITOR_WITH_AUDIO
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif
#if PP_EDITOR_WITH_SCRIPTING
#include "Core/FileWatcher.h"
#include "Scripting/ScriptHost.h"
#endif

#include <functional>
#include <map>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
#if PP_EDITOR_WITH_SCRIPTING
/** The editor's use of the script host: field descriptions (cached until a reload), hot reload, watching assemblies. */
class FHostScripting final : public IEditorScripting
{
public:
	FHostScripting(FScriptHost& InHost, std::vector<std::filesystem::path> InAssemblies)
		: Host(InHost), Assemblies(std::move(InAssemblies)), Watcher(Assemblies)
	{
	}

	const std::vector<FScriptField>* DescribeScript(std::string_view ClassName) override
	{
		auto Found = Descriptions.find(ClassName);
		if (Found == Descriptions.end())
		{
			// Unknown classes are remembered too, so they are reported once, not every frame.
			Found = Descriptions.emplace(std::string(ClassName), Host.DescribeScript(ClassName)).first;
		}
		return Found->second ? &*Found->second : nullptr;
	}

	const std::vector<std::string>& GetScriptClasses() override
	{
		if (!Classes)
		{
			Classes = Host.GetScriptClasses();
		}
		return *Classes;
	}

	void OnPlayStarting() override
	{
		// Static members last as long as the assemblies are loaded. The first time they are as good as new.
		if (bHavePlayed)
		{
			ReloadScripts(nullptr);
		}
		bHavePlayed = true;
	}

	bool ReloadScripts(FScene* PlayScene) override
	{
		Descriptions.clear();
		Classes.reset();
		// The files as they are now are the ones loaded, so their change is not reported again.
		Watcher.Reset();
		// Without a scene playing, an empty one: the edited scene's scripts must not start.
		FScene Empty;
		bool bReloaded = Host.ReloadAssemblies(PlayScene != nullptr ? *PlayScene : Empty);
		// Assemblies that did not exist when the editor started (a new project's, before its first build) load now.
		for (const std::filesystem::path& Assembly : Assemblies)
		{
			std::error_code Error;
			if (!Host.IsAssemblyLoaded(Assembly) && std::filesystem::exists(Assembly, Error))
			{
				bReloaded = Host.LoadAssembly(Assembly) && bReloaded;
			}
		}
		return bReloaded;
	}

	bool HaveScriptsChanged() override { return Watcher.Poll(); }

	std::vector<FScriptEntry> GetLiveScripts(FScene& Scene, FEntity Entity) override
	{
		return Host.GetLiveScripts(Scene, Entity);
	}

private:
	FScriptHost& Host;
	std::vector<std::filesystem::path> Assemblies;
	FFileWatcher Watcher;
	std::map<std::string, std::optional<std::vector<FScriptField>>, std::less<>> Descriptions;
	std::optional<std::vector<std::string>> Classes;
	bool bHavePlayed = false;
};
#endif

/** The project's settings from its Project.json, or defaults without one; problems are logged. */
FProject LoadProjectSettings(const std::filesystem::path& ProjectRoot)
{
	const std::filesystem::path File = ProjectRoot / FProject::FileName;
	std::error_code Error;
	if (!std::filesystem::exists(File, Error))
	{
		return FProject{};
	}
	FProjectLoadResult Result = LoadProjectFile(File);
	for (const std::string& Warning : Result.Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", FProject::FileName, Warning.c_str());
	}
	if (!Result.bSuccess)
	{
		PP_LOG(Editor, Error, "Cannot read %s: %s", FProject::FileName, Result.Error.c_str());
	}
	return std::move(Result.Project);
}
} // namespace

struct FEditorInstance::FImpl
{
	/** Play mode's systems: those of an exported game (AddGameSessionSystems), over the editor's audio and scripts. */
	void AddPlaySystems(FScene& Scene, FEngineLoop& Loop);

#if PP_EDITOR_WITH_AUDIO
	std::unique_ptr<FAudioEngine> Audio;
#endif
#if PP_EDITOR_WITH_SCRIPTING
	std::unique_ptr<FScriptHost> Scripts;
	std::unique_ptr<FHostScripting> EditorScripting;
#endif
	std::string StartScene;
	std::filesystem::path ProjectRoot;
	/** In the project, where the exported game's are with the user's other files: the two do not mix. */
	std::optional<FSaveGameStore> SaveGames;
	/** Declared last, so it is destroyed before the modules. */
	std::unique_ptr<FEditor> Editor;
};

void FEditorInstance::FImpl::AddPlaySystems(FScene& Scene, FEngineLoop& Loop)
{
	FAudioEngine* AudioEngine = nullptr;
	FScriptHost* ScriptHost = nullptr;
#if PP_EDITOR_WITH_AUDIO
	AudioEngine = Audio.get();
#endif
#if PP_EDITOR_WITH_SCRIPTING
	ScriptHost = Scripts.get();
#endif
	FGameSessionDesc Desc;
	Desc.Types = &Editor->GetTypes();
	Desc.Assets = &Editor->GetAssets();
	Desc.Levels = Editor->GetLevelLoader();
	Desc.Renderer = &Editor->GetRenderer();
	Desc.Animations = &Editor->GetAnimations();
	Desc.Input = &Editor->GetGameInput();
	Desc.Audio = AudioEngine;
	Desc.Gameplay = &Editor->GetGameplay().GetHost();
	Desc.SaveGames = SaveGames ? &*SaveGames : nullptr;
	// Read at each start, so that changes to the settings count without starting the editor again.
	const FProject Project = LoadProjectSettings(ProjectRoot);
	ApplyRenderingSettings(Editor->GetRenderer(), Project.Rendering);
	Desc.Levels->SetLoadingScene(Project.LoadingScene);
	Desc.GameInstance = Project.GameInstance;
	Desc.GameMode = Project.GameMode;
	Desc.PlayerInput = Project.Input;
	Desc.Scripts = ScriptHost;
	AddGameSessionSystems(Scene, Loop, Desc);
}

FEditorInstance::FEditorInstance() : Impl(std::make_unique<FImpl>()) {}

FEditorInstance::~FEditorInstance()
{
	if (Impl->Editor)
	{
		Impl->Editor->Stop();
		Impl->Editor->SetScripting(nullptr);
	}
#if PP_EDITOR_WITH_SCRIPTING
	Impl->EditorScripting.reset();
	Impl->Scripts.reset();
#endif
	Impl->Editor.reset();
}

bool FEditorInstance::Create(FRenderDevice& Device, FEditorInstanceDesc Desc)
{
	FImpl& State = *Impl;
	FEditorDesc& EditorDesc = Desc.Editor;
	EditorDesc.PlaySystems = [&State](FScene& Scene, FEngineLoop& Loop) { State.AddPlaySystems(Scene, Loop); };
#if PP_EDITOR_WITH_AUDIO
	EditorDesc.PlayStarting = [&State]
	{
		if (State.Audio)
		{
			State.Audio->ResetVolumes();
		}
	};
#endif
	EditorDesc.Navigation = [](const FRenderer& Renderer) { return MakeNavigationSystem(&Renderer); };
	EditorDesc.PreviewPhysics = [](const FRenderer& Renderer) { return MakePhysicsWorld(&Renderer); };
	EditorDesc.GameBuild.bKeepBuildServers = Desc.bKeepBuildServers;
	EditorDesc.ProjectChanged = [&State](const FProject& Project)
	{ ApplyRenderingSettings(State.Editor->GetRenderer(), Project.Rendering); };
#if PP_EDITOR_WITH_SCRIPTING
	if (EditorDesc.DotNetRoot.empty())
	{
		EditorDesc.DotNetRoot = FindDotNetRoot();
	}
#endif
	FWindow* const Window = Desc.Window;
	State.Editor = FEditor::Create(Device, Window, EditorDesc);
	if (!State.Editor)
	{
		return false;
	}
	FEditor& Editor = *State.Editor;
	// With a window, scene files are chosen in the system's dialogs, in front of it; offscreen, by typed paths.
	if (Window != nullptr)
	{
		FEditorFileDialogs Dialogs;
		Dialogs.Open = [Window](const FFileDialogDesc& DialogDesc)
		{
			FFileDialogDesc InFront = DialogDesc;
			InFront.Parent = Window;
			return ShowOpenFileDialog(InFront);
		};
		Dialogs.Save = [Window](const FFileDialogDesc& DialogDesc)
		{
			FFileDialogDesc InFront = DialogDesc;
			InFront.Parent = Window;
			return ShowSaveFileDialog(InFront);
		};
		Dialogs.PickFolder = [Window](const FFileDialogDesc& DialogDesc)
		{
			FFileDialogDesc InFront = DialogDesc;
			InFront.Parent = Window;
			return ShowPickFolderDialog(InFront);
		};
		Editor.SetFileDialogs(std::move(Dialogs));
	}
	// Created after the editor, so what goes wrong shows in its log panel.
	const FProject Project = LoadProjectSettings(EditorDesc.ProjectRoot);
	State.StartScene = Project.StartScene;
	ApplyRenderingSettings(Editor.GetRenderer(), Project.Rendering);
	State.ProjectRoot = EditorDesc.ProjectRoot;
	State.SaveGames.emplace(MakeSaveGamesPath(EditorDesc.ProjectRoot));
	Editor.SetGameModule(Project.GameModule);
#if PP_EDITOR_WITH_AUDIO
	FAudioEngineDesc AudioDesc;
	AudioDesc.bUseDevice = Desc.bAudible;
	State.Audio = FAudioEngine::Create(AudioDesc);
	if (State.Audio)
	{
		RegisterAudioAssets(Editor.GetAssets(), *State.Audio);
	}
#endif
	const bool bHasScripts = !Project.ScriptProject.empty() || !Project.ScriptAssemblies.empty();
#if PP_EDITOR_WITH_SCRIPTING
	FScriptHostDesc ScriptDesc;
	ScriptDesc.EngineAssemblyDirectory = Desc.EngineAssemblyDirectory;
	ScriptDesc.Types = &Editor.GetTypes();
	ScriptDesc.Assets = &Editor.GetAssets();
	if (bHasScripts)
	{
		State.Scripts = FScriptHost::Create(ScriptDesc);
	}
	if (State.Scripts)
	{
		// Failures are logged; the scripts of other assemblies still run, and a rebuilt assembly is picked up. One that
		// is not built yet loads when it is (FHostScripting::ReloadScripts).
		std::vector<std::filesystem::path> Assemblies;
		for (const std::string& Assembly : Project.ScriptAssemblies)
		{
			Assemblies.push_back(EditorDesc.ProjectRoot / PathFromUtf8(Assembly));
			std::error_code Error;
			if (std::filesystem::exists(Assemblies.back(), Error))
			{
				State.Scripts->LoadAssembly(Assemblies.back());
			}
			else
			{
				PP_LOG(Editor, Log, "%s is not built yet: Compile (Ctrl+B) builds it", Assembly.c_str());
			}
		}
		State.EditorScripting = std::make_unique<FHostScripting>(*State.Scripts, std::move(Assemblies));
		Editor.SetScripting(State.EditorScripting.get());
		if (!Project.ScriptProject.empty())
		{
			// "dotnet msbuild -restore" rather than "dotnet build", which repeats every error and warning in a
			// summary whatever the logger parameters say. The project compiles against the engine's assembly
			// (ScriptEngineAssemblyProperty), and is optimised when the engine is.
			const std::u8string EngineAssembly =
				(Desc.EngineAssemblyDirectory / "PolygonPounder.Scripting.dll").generic_u8string();
			FProcessDesc Build;
			Build.Program = Desc.DotNet;
			Build.Arguments = {"msbuild",
							   Project.ScriptProject,
							   "-restore",
							   "-nologo",
							   "-verbosity:minimal",
							   "-clp:NoSummary",
							   bIsDebugBuild ? "-p:Configuration=Debug" : "-p:Configuration=Release",
							   std::string("-p:") + ScriptEngineAssemblyProperty + "=" +
								   std::string(EngineAssembly.begin(), EngineAssembly.end())};
			if (!Desc.bKeepBuildServers)
			{
				Build.Arguments.insert(Build.Arguments.end(), {"-nodeReuse:false", "-p:UseSharedCompilation=false"});
			}
			Build.WorkingDirectory = EditorDesc.ProjectRoot;
			Editor.SetScriptBuild(std::move(Build));
		}
	}
#else
	if (bHasScripts)
	{
		PP_LOG(Editor, Warning, "This editor was built without C# scripting: the project's scripts will not run");
	}
#endif
	return true;
}

FEditor& FEditorInstance::Get()
{
	return *Impl->Editor;
}

const std::string& FEditorInstance::GetStartScene() const
{
	return Impl->StartScene;
}

bool FEditorInstance::HasScripting() const
{
#if PP_EDITOR_WITH_SCRIPTING
	return Impl->Scripts != nullptr;
#else
	return false;
#endif
}

void FEditorInstance::UpdateGameInput(const FInputState& WindowInput)
{
	Impl->Editor->UpdateGameInput(WindowInput);
}
