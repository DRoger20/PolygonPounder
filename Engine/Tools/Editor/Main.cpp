// The Polygon Pounder scene editor.
//
//   Editor [--project DIR] [--scene FILE]   opens a window on the project (default: the working directory)
//   ... --new-project NAME                  first creates the project in DIR from the template (Core/ProjectTemplate.h)
//                                           unless DIR already has a Project.json, then carries on as asked
//   ... --screenshot OUT.png [--size WxH] [--frames N]
//                                           renders N editor frames offscreen (no window needed) and saves the last
//   ... --frames N                          closes the window after N frames (smoke tests)
//   ... --select NAME                       selects the first entity called NAME (its gizmo shows in screenshots)
//   ... --play                              starts in play mode (screenshots then show the scene N frames in)
//   ... --agent                             serves the agent API (Editor/AgentApi.h) without a window: one JSON
//                                           request per line on standard input, one response per line on standard
//                                           output (log messages go to standard error)
//   ... --mcp                               serves the agent API as a Model Context Protocol server (JSON-RPC over
//                                           standard input and output) without a window, for AI agents to use as tools
//   ... --agent-commands FILE [--agent-output OUT]
//                                           runs a JSON array of agent requests without a window, writes the responses
//                                           to OUT (or standard output) and exits with 1 if one failed
//
// FILE is relative to the project folder; without one, the project's start scene opens. The project's Project.json
// (see Core/Project.h) names its script assemblies. Play mode runs physics, audio and C# scripts, as far as the build
// has those modules; scripting finds the engine's managed assembly in the Managed folder next to the executable.
// Scripts reload when their assemblies change on disk (or load once first built), and read the keyboard and mouse only
// while the game has the viewport's focus. Building them passes the Managed folder's engine assembly to the C# project.

#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Editor/AgentApi.h"
#include "Editor/Editor.h"
#include "Editor/McpServer.h"
#include "Graphics/RenderDevice.h"
#include "Platform/Input.h"
#include "Platform/Window.h"

#if PP_EDITOR_WITH_PHYSICS
#include "Physics/PhysicsWorld.h"
#endif
#if PP_EDITOR_WITH_AUDIO
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif
#if PP_EDITOR_WITH_SCRIPTING
#include "Core/FileWatcher.h"
#include "Platform/ExecutablePath.h"
#include "Scripting/ScriptHost.h"
#endif

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
struct FArguments
{
	std::filesystem::path Project;
	std::string Scene;
	std::string Select;
	std::string ScreenshotPath;
	uint32 Width = 1280;
	uint32 Height = 720;
	uint64 MaxFrames = 0;
	bool bPlay = false;
	bool bAgent = false;
	bool bMcp = false;
	std::string AgentCommands;
	std::string AgentOutput;
	std::string NewProject;
};

std::filesystem::path FromUtf8(const std::string& Text)
{
	return std::filesystem::path(std::u8string(Text.begin(), Text.end()));
}

std::string ToUtf8(const std::filesystem::path& Path)
{
	const std::u8string Text = Path.generic_u8string();
	return std::string(Text.begin(), Text.end());
}

#if PP_EDITOR_WITH_AUDIO
/**
 * Runs the editor's audio engine while playing. It lives as long as the editor, because sound assets are loaded through
 * it, so play mode only resets it: when play starts, so sources play on start, and when it stops, to silence them.
 */
class FPlayAudioSystem final : public FSystem
{
public:
	explicit FPlayAudioSystem(FAudioEngine& InEngine) : Engine(InEngine) { Engine.Reset(); }
	~FPlayAudioSystem() override { Engine.Reset(); }

	FPlayAudioSystem(const FPlayAudioSystem&) = delete;
	FPlayAudioSystem& operator=(const FPlayAudioSystem&) = delete;

	void OnUpdate(FScene& Scene, double DeltaSeconds) override { Engine.Update(Scene, DeltaSeconds); }

private:
	FAudioEngine& Engine;
};
#endif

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

private:
	FScriptHost& Host;
	std::vector<std::filesystem::path> Assemblies;
	FFileWatcher Watcher;
	std::map<std::string, std::optional<std::vector<FScriptField>>, std::less<>> Descriptions;
	std::optional<std::vector<std::string>> Classes;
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

/**
 * The editor together with the modules its play mode uses, which live as long as it does: the audio engine (sound
 * assets load through it) and the script host (the .NET runtime starts once). They are torn down in the order they
 * depend on each other: play stops, then the script host goes (it uses the editor's types and assets), then the
 * editor, then the audio engine.
 */
class FEditorInstance
{
public:
	FEditorInstance() = default;
	~FEditorInstance();

	FEditorInstance(const FEditorInstance&) = delete;
	FEditorInstance& operator=(const FEditorInstance&) = delete;

	/**
	 * Creates the editor and connects the modules to it; false if the editor cannot be created. Sound is audible only
	 * with bAudible.
	 */
	bool Create(FRenderDevice& Device, FEditorDesc Desc, FWindow* Window, bool bAudible);

	FEditor& Get() { return *Editor; }

	/** The scene the project opens with, if it names one. */
	const std::string& GetStartScene() const { return StartScene; }

	/** Passes the window's input on to scripts while the game has the viewport, and nothing otherwise. Every frame. */
	void UpdateGameInput(const FInputState& WindowInput)
	{
		Editor->GetGameInput().Follow(WindowInput, Editor->WantsGameInput());
	}

private:
	/** Play mode's systems, in the order they run: physics, audio, then scripts (which use both). */
	void AddPlaySystems(FScene& Scene, FEngineLoop& Loop);

#if PP_EDITOR_WITH_AUDIO
	std::unique_ptr<FAudioEngine> Audio;
#endif
#if PP_EDITOR_WITH_SCRIPTING
	std::unique_ptr<FScriptHost> Scripts;
	std::unique_ptr<FHostScripting> EditorScripting;
#endif
	std::string StartScene;
	/** Declared last, so it is destroyed before the modules. */
	std::unique_ptr<FEditor> Editor;
};

FEditorInstance::~FEditorInstance()
{
	if (Editor)
	{
		Editor->Stop();
		Editor->SetScripting(nullptr);
	}
#if PP_EDITOR_WITH_SCRIPTING
	EditorScripting.reset();
	Scripts.reset();
#endif
}

bool FEditorInstance::Create(FRenderDevice& Device, FEditorDesc Desc, FWindow* Window, bool bAudible)
{
	Desc.PlaySystems = [this](FScene& Scene, FEngineLoop& Loop) { AddPlaySystems(Scene, Loop); };
	Editor = FEditor::Create(Device, Window, Desc);
	if (!Editor)
	{
		return false;
	}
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
		Editor->SetFileDialogs(std::move(Dialogs));
	}
	// Created after the editor, so what goes wrong shows in its log panel.
	const FProject Project = LoadProjectSettings(Desc.ProjectRoot);
	StartScene = Project.StartScene;
#if PP_EDITOR_WITH_AUDIO
	FAudioEngineDesc AudioDesc;
	AudioDesc.bUseDevice = bAudible;
	Audio = FAudioEngine::Create(AudioDesc);
	if (Audio)
	{
		RegisterAudioAssets(Editor->GetAssets(), *Audio);
	}
#else
	(void)bAudible;
#endif
#if PP_EDITOR_WITH_SCRIPTING
	FScriptHostDesc ScriptDesc;
	ScriptDesc.EngineAssemblyDirectory = GetExecutablePath().parent_path() / "Managed";
	ScriptDesc.Types = &Editor->GetTypes();
	ScriptDesc.Assets = &Editor->GetAssets();
	ScriptDesc.Input = &Editor->GetGameInput();
	Scripts = FScriptHost::Create(ScriptDesc);
	if (Scripts)
	{
		// Failures are logged; the scripts of other assemblies still run, and a rebuilt assembly is picked up. One that
		// is not built yet loads when it is (FHostScripting::ReloadScripts).
		std::vector<std::filesystem::path> Assemblies;
		for (const std::string& Assembly : Project.ScriptAssemblies)
		{
			Assemblies.push_back(Desc.ProjectRoot / FromUtf8(Assembly));
			std::error_code Error;
			if (std::filesystem::exists(Assemblies.back(), Error))
			{
				Scripts->LoadAssembly(Assemblies.back());
			}
			else
			{
				PP_LOG(Editor, Log, "%s is not built yet: Build Scripts (Ctrl+B) builds it", Assembly.c_str());
			}
		}
		EditorScripting = std::make_unique<FHostScripting>(*Scripts, std::move(Assemblies));
		Editor->SetScripting(EditorScripting.get());
		if (!Project.ScriptProject.empty())
		{
			// dotnet on the PATH, as the .NET SDK installs it. "dotnet msbuild -restore" rather than "dotnet build",
			// which repeats every error and warning in a summary whatever the logger parameters say.
			FProcessDesc Build;
			Build.Program = "dotnet";
			// The engine's assembly, for the project to compile against (ScriptEngineAssemblyProperty).
			Build.Arguments = {"msbuild",
							   Project.ScriptProject,
							   "-restore",
							   "-nologo",
							   "-verbosity:minimal",
							   "-clp:NoSummary",
							   std::string("-p:") + ScriptEngineAssemblyProperty + "=" +
								   ToUtf8(ScriptDesc.EngineAssemblyDirectory / "PolygonPounder.Scripting.dll")};
			Build.WorkingDirectory = Desc.ProjectRoot;
			Editor->SetScriptBuild(std::move(Build));
		}
	}
#else
	if (!Project.ScriptAssemblies.empty())
	{
		PP_LOG(Editor, Warning, "This editor was built without C# scripting: the project's scripts will not run");
	}
#endif
	return true;
}

void FEditorInstance::AddPlaySystems(FScene& Scene, FEngineLoop& Loop)
{
	IPhysicsWorld* Physics = nullptr;
	IAudioEngine* AudioEngine = nullptr;
#if PP_EDITOR_WITH_PHYSICS
	if (std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create())
	{
		Physics = World.get();
		Loop.AddSystem(std::make_unique<FPhysicsSystem>(std::move(World)));
	}
#endif
#if PP_EDITOR_WITH_AUDIO
	if (Audio)
	{
		AudioEngine = Audio.get();
		Loop.AddSystem(std::make_unique<FPlayAudioSystem>(*Audio));
	}
#endif
#if PP_EDITOR_WITH_SCRIPTING
	if (Scripts)
	{
		// Destroyed first when play stops, so OnDestroy still has physics and audio.
		Loop.AddSystem(std::make_unique<FScriptSessionSystem>(*Scripts, Scene, Physics, AudioEngine));
	}
#else
	(void)Scene;
	(void)Physics;
	(void)AudioEngine;
	(void)Loop;
#endif
}

/** Parses "WIDTHxHEIGHT" with both sizes positive. */
bool ParseSize(std::string_view Text, uint32& OutWidth, uint32& OutHeight)
{
	const size_t Separator = Text.find('x');
	if (Separator == std::string_view::npos)
	{
		return false;
	}
	uint32 Width = 0;
	uint32 Height = 0;
	const std::string_view WidthText = Text.substr(0, Separator);
	const std::string_view HeightText = Text.substr(Separator + 1);
	const auto [WidthEnd, WidthError] = std::from_chars(WidthText.data(), WidthText.data() + WidthText.size(), Width);
	const auto [HeightEnd, HeightError] =
		std::from_chars(HeightText.data(), HeightText.data() + HeightText.size(), Height);
	if (WidthError != std::errc() || HeightError != std::errc() || WidthEnd != WidthText.data() + WidthText.size() ||
		HeightEnd != HeightText.data() + HeightText.size() || Width == 0 || Height == 0)
	{
		return false;
	}
	OutWidth = Width;
	OutHeight = Height;
	return true;
}

bool ParseArguments(int Argc, char** Argv, FArguments& Out)
{
	for (int32 Index = 1; Index < Argc; ++Index)
	{
		const char* Argument = Argv[Index];
		const bool bHasValue = Index + 1 < Argc;
		if (std::strcmp(Argument, "--project") == 0 && bHasValue)
		{
			Out.Project = FromUtf8(Argv[++Index]);
		}
		else if (std::strcmp(Argument, "--scene") == 0 && bHasValue)
		{
			Out.Scene = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--select") == 0 && bHasValue)
		{
			Out.Select = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--screenshot") == 0 && bHasValue)
		{
			Out.ScreenshotPath = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--size") == 0 && bHasValue)
		{
			if (!ParseSize(Argv[++Index], Out.Width, Out.Height))
			{
				std::fprintf(stderr, "--size expects WIDTHxHEIGHT, e.g. 1280x720\n");
				return false;
			}
		}
		else if (std::strcmp(Argument, "--frames") == 0 && bHasValue)
		{
			Out.MaxFrames = std::strtoull(Argv[++Index], nullptr, 10);
		}
		else if (std::strcmp(Argument, "--play") == 0)
		{
			Out.bPlay = true;
		}
		else if (std::strcmp(Argument, "--agent") == 0)
		{
			Out.bAgent = true;
		}
		else if (std::strcmp(Argument, "--mcp") == 0)
		{
			Out.bMcp = true;
		}
		else if (std::strcmp(Argument, "--agent-commands") == 0 && bHasValue)
		{
			Out.AgentCommands = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--agent-output") == 0 && bHasValue)
		{
			Out.AgentOutput = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--new-project") == 0 && bHasValue)
		{
			Out.NewProject = Argv[++Index];
		}
		else
		{
			std::fprintf(stderr,
						 "Usage: Editor [--project DIR [--new-project NAME]] [--scene FILE] [--select NAME] [--play] "
						 "[--screenshot OUT.png [--size WxH]] [--frames N] [--agent | --mcp | --agent-commands FILE "
						 "[--agent-output OUT]]\n");
			return false;
		}
	}
	if (Out.Project.empty())
	{
		Out.Project = std::filesystem::current_path();
	}
	return true;
}

/**
 * Opens the scene (the argument's, or the project's start scene), selects and plays as the arguments ask; false (after
 * logging) if opening or selecting fails.
 */
bool OpenStartScene(FEditorInstance& Instance, const FArguments& Arguments)
{
	FEditor& Editor = Instance.Get();
	const std::string& Scene = Arguments.Scene.empty() ? Instance.GetStartScene() : Arguments.Scene;
	if (!Scene.empty() && !Editor.OpenScene(FromUtf8(Scene)))
	{
		return false;
	}
	if (!Arguments.Select.empty())
	{
		const FEntity Entity = Editor.GetSession().GetScene().FindEntityByName(Arguments.Select);
		if (Entity.IsNull())
		{
			PP_LOG(Editor, Error, "No entity is called '%s'", Arguments.Select.c_str());
			return false;
		}
		Editor.GetSession().Select(Entity);
	}
	if (Arguments.bPlay)
	{
		Editor.Play();
	}
	return true;
}

/**
 * --new-project: creates the project from the template, unless the folder already has one (so the same command line,
 * an MCP client's for example, works every time). Reports on standard error, which the agent modes leave to logs.
 */
bool CreateNewProject(const FArguments& Arguments)
{
	if (Arguments.NewProject.empty())
	{
		return true;
	}
	std::error_code Error;
	if (std::filesystem::exists(Arguments.Project / FProject::FileName, Error))
	{
		std::fprintf(stderr, "%s already has a project; opening it\n", ToUtf8(Arguments.Project).c_str());
		return true;
	}
	const FProjectTemplateResult Result = CreateProjectFromTemplate(Arguments.Project, Arguments.NewProject);
	if (!Result.bSuccess)
	{
		std::fprintf(stderr, "Cannot create the project: %s\n", Result.Error.c_str());
		return false;
	}
	std::fprintf(stderr,
				 "Created project %s in %s\n",
				 Result.Project.Name.c_str(),
				 ToUtf8(std::filesystem::absolute(Arguments.Project, Error)).c_str());
	return true;
}

/**
 * The agent modes: a file of requests (--agent-commands), or a session over standard input and output, in the agent
 * API's own format (--agent) or as an MCP server (--mcp).
 */
int RunAgent(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FEditorDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	FEditorInstance Instance;
	if (!Instance.Create(*Device, Desc, nullptr, false) || !OpenStartScene(Instance, Arguments))
	{
		return EXIT_FAILURE;
	}
	FAgentApi Api(Instance.Get());
	if (Arguments.bAgent)
	{
		Api.Serve(std::cin, std::cout);
		return EXIT_SUCCESS;
	}
	if (Arguments.bMcp)
	{
		FMcpServer Server(Api, PP_VERSION);
		Server.Serve(std::cin, std::cout);
		return EXIT_SUCCESS;
	}

	std::string Error;
	const std::optional<FJson> Requests = LoadJsonFile(FromUtf8(Arguments.AgentCommands), &Error);
	if (!Requests)
	{
		PP_LOG(Editor, Error, "Cannot read %s: %s", Arguments.AgentCommands.c_str(), Error.c_str());
		return EXIT_FAILURE;
	}
	const FJson Responses = Api.ExecuteAll(*Requests);
	if (Arguments.AgentOutput.empty())
	{
		std::cout << WriteJson(Responses) << std::endl;
	}
	else if (!SaveJsonFile(FromUtf8(Arguments.AgentOutput), Responses))
	{
		PP_LOG(Editor, Error, "Cannot write %s", Arguments.AgentOutput.c_str());
		return EXIT_FAILURE;
	}
	const bool bAllOk = std::all_of(
		Responses.begin(), Responses.end(), [](const FJson& Response) { return Response.value("Ok", false); });
	return bAllOk ? EXIT_SUCCESS : EXIT_FAILURE;
}

int RunScreenshot(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FEditorDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	Desc.TargetFormat = nvrhi::Format::RGBA8_UNORM;
	FEditorInstance Instance;
	nvrhi::TextureHandle Target =
		Device->CreateRenderTarget(Arguments.Width, Arguments.Height, Desc.TargetFormat, "Editor Screenshot");
	if (!Target || !Instance.Create(*Device, Desc, nullptr, false) || !OpenStartScene(Instance, Arguments))
	{
		return EXIT_FAILURE;
	}
	FEditor& Editor = Instance.Get();
	// Docking settles over the first frames, so a few are drawn before the one that is saved.
	const uint64 NumFrames = Arguments.MaxFrames > 0 ? Arguments.MaxFrames : 3;
	for (uint64 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Editor.Frame(1.0 / 60.0, Target);
		Device->EndOffscreenFrame();
	}

	FImageData Image;
	Image.Width = Arguments.Width;
	Image.Height = Arguments.Height;
	if (!Device->ReadbackTexture(Target, Image.Pixels) || !SavePng(Arguments.ScreenshotPath, Image))
	{
		PP_LOG(Editor, Error, "Cannot write %s", Arguments.ScreenshotPath.c_str());
		return EXIT_FAILURE;
	}
	if (Device->GetErrorCount() != 0)
	{
		PP_LOG(Editor, Error, "%u graphics errors were reported", Device->GetErrorCount());
		return EXIT_FAILURE;
	}
	std::fprintf(stderr, "Wrote %s\n", Arguments.ScreenshotPath.c_str());
	return EXIT_SUCCESS;
}

int RunWindowed(const FArguments& Arguments)
{
	FWindowDesc WindowDesc;
	WindowDesc.Title = "Polygon Pounder Editor";
	WindowDesc.Width = static_cast<int32>(Arguments.Width);
	WindowDesc.Height = static_cast<int32>(Arguments.Height);
	std::unique_ptr<FWindow> Window = FWindow::Create(WindowDesc);
	if (!Window)
	{
		return EXIT_FAILURE;
	}
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{}, Window.get());
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FEditorDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	Desc.IniPath = (Arguments.Project / "Editor.ini").string();
	Desc.TargetFormat = Device->GetBackBufferFormat();
	FEditorInstance Instance;
	if (!Instance.Create(*Device, Desc, Window.get(), true))
	{
		return EXIT_FAILURE;
	}
	// Problems are shown in the log panel; the editor then starts with an empty scene or no selection.
	OpenStartScene(Instance, Arguments);

	FEditor& Editor = Instance.Get();
	double LastTime = FWindow::GetTimeSeconds();
	for (uint64 Frame = 0; !Editor.WantsToQuit() && (Arguments.MaxFrames == 0 || Frame < Arguments.MaxFrames); ++Frame)
	{
		Window->PollEvents();
		Instance.UpdateGameInput(Window->GetInput());
		if (Window->ShouldClose())
		{
			// Closing the window is a quit request like any other: unsaved changes are confirmed first.
			Window->CancelClose();
			Editor.RequestQuit();
		}
		const double Now = FWindow::GetTimeSeconds();
		const double DeltaSeconds = Now - LastTime;
		LastTime = Now;
		if (!Device->BeginFrame())
		{
			continue;
		}
		Editor.Frame(DeltaSeconds, Device->GetBackBuffer());
		Device->Present();
	}
	return EXIT_SUCCESS;
}
} // namespace

int main(int Argc, char** Argv)
{
	FArguments Arguments;
	if (!ParseArguments(Argc, Argv, Arguments) || !CreateNewProject(Arguments))
	{
		return EXIT_FAILURE;
	}
	if (Arguments.bAgent || Arguments.bMcp || !Arguments.AgentCommands.empty())
	{
		return RunAgent(Arguments);
	}
	return Arguments.ScreenshotPath.empty() ? RunWindowed(Arguments) : RunScreenshot(Arguments);
}
