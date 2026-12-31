// The Polygon Pounder scene editor.
//
//   Editor [--project DIR] [--scene FILE]   opens a window on the project (default: the working directory)
//   ... --new-project NAME [--csharp]       first creates the project in DIR from the template
//   (Core/ProjectTemplate.h),
//                                           with C++ code or C# scripts, unless DIR already has a Project.json, then
//                                           carries on as asked
//   ... --screenshot OUT.png [--size WxH] [--frames N]
//                                           renders N editor frames offscreen (no window needed) and saves the last
//   ... --frames N                          closes the window after N frames (smoke tests)
//   ... --select NAME                       selects the first entity called NAME (its gizmo shows in screenshots);
//                                           several times, several entities
//   ... --play                              starts in play mode (screenshots then show the scene N frames in)
//   ... --agent                             serves the agent API (Editor/AgentApi.h) without a window: one JSON
//                                           request per line on standard input, one response per line on standard
//                                           output (log messages go to standard error)
//   ... --mcp                               serves the agent API as a Model Context Protocol server (JSON-RPC over
//                                           standard input and output) without a window, for AI agents to use as tools
//   ... --agent-commands FILE [--agent-output OUT]
//                                           runs a JSON array of agent requests without a window, writes the responses
//                                           to OUT (or standard output) and exits with 1 if one failed
//   ... --export OUT                        compiles the project's code, if it has any, and exports the game into the
//                                           folder OUT (relative to the working directory) without a window: the Player
//                                           app, renamed after the project, with the content it plays
//
// FILE is relative to the project folder; without one, the project's start scene opens. The project's Project.json
// (see Core/Project.h) names its C++ module and its script assemblies. Play mode runs physics, audio, the C++ code and
// C# scripts, as far as the build has those modules; the game's code reads the keyboard and mouse only while the game
// has the viewport's focus. C++ code is compiled as GameBuild.json next to the executable says (Editor/GameBuild.h),
// and scripts against the engine's managed assembly in the Managed folder next to it. Code that changed on disk is
// loaded again. With a window, C++ code that is not compiled for this build of the engine is compiled at once. Games
// export with the Player app in the Player folder next to the executable (Core/GameExport.h).

#include "Core/CommandLine.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Editor/AgentApi.h"
#include "Editor/Editor.h"
#include "Editor/McpServer.h"
#include "EditorHost/EditorInstance.h"
#include "Graphics/RenderDevice.h"
#include "Platform/ExecutablePath.h"
#include "Platform/Input.h"
#include "Platform/Window.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
struct FArguments
{
	std::filesystem::path Project;
	std::string Scene;
	std::vector<std::string> Select;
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
	EProjectLanguage NewProjectLanguage = EProjectLanguage::Cpp;
	std::string Export;
};

bool ParseArguments(int Argc, char** Argv, FArguments& Out)
{
	for (int32 Index = 1; Index < Argc; ++Index)
	{
		const char* Argument = Argv[Index];
		const bool bHasValue = Index + 1 < Argc;
		if (std::strcmp(Argument, "--project") == 0 && bHasValue)
		{
			Out.Project = PathFromUtf8(Argv[++Index]);
		}
		else if (std::strcmp(Argument, "--scene") == 0 && bHasValue)
		{
			Out.Scene = Argv[++Index];
		}
		else if (std::strcmp(Argument, "--select") == 0 && bHasValue)
		{
			Out.Select.emplace_back(Argv[++Index]);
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
		else if (std::strcmp(Argument, "--csharp") == 0)
		{
			Out.NewProjectLanguage = EProjectLanguage::CSharp;
		}
		else if (std::strcmp(Argument, "--export") == 0 && bHasValue)
		{
			Out.Export = Argv[++Index];
		}
		else
		{
			std::fprintf(
				stderr,
				"Usage: Editor [--project DIR [--new-project NAME [--csharp]]] [--scene FILE] [--select NAME] [--play] "
				"[--screenshot OUT.png [--size WxH]] [--frames N] [--agent | --mcp | --agent-commands FILE "
				"[--agent-output OUT] | --export OUT]\n");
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
 * The editor on the project the arguments name, silent. The build puts what it needs next to the app: the engine's
 * managed assembly in the Managed folder, the Player app for game exports in the Player folder, and how to compile C++
 * code in GameBuild.json.
 */
FEditorInstanceDesc MakeInstanceDesc(const FArguments& Arguments, FWindow* Window)
{
	const std::filesystem::path Executable = GetExecutablePath();
	FEditorInstanceDesc Desc;
	Desc.Editor.ProjectRoot = Arguments.Project;
	Desc.Window = Window;
	Desc.EngineAssemblyDirectory = Executable.parent_path() / "Managed";
	std::filesystem::path Player = Executable.parent_path() / "Player" / "Player";
	Player += Executable.extension();
	std::error_code Error;
	if (std::filesystem::is_regular_file(Player, Error))
	{
		Desc.Editor.PlayerExecutable = Player;
	}
	std::string BuildError;
	const std::filesystem::path BuildFile = Executable.parent_path() / FGameBuildSettings::FileName;
	if (!LoadGameBuildSettings(BuildFile, Desc.Editor.GameBuild, BuildError))
	{
		PP_LOG(Editor,
			   Warning,
			   "C++ code cannot be compiled: cannot read %s: %s",
			   PathToUtf8(BuildFile).c_str(),
			   BuildError.c_str());
	}
	return Desc;
}

/**
 * Opens the scene (the argument's, or the project's start scene), selects and plays as the arguments ask; false (after
 * logging) if opening or selecting fails.
 */
bool OpenStartScene(FEditorInstance& Instance, const FArguments& Arguments)
{
	FEditor& Editor = Instance.Get();
	const std::string& Scene = Arguments.Scene.empty() ? Instance.GetStartScene() : Arguments.Scene;
	if (!Scene.empty() && !Editor.OpenScene(PathFromUtf8(Scene)))
	{
		return false;
	}
	std::vector<FEntity> Selected;
	for (const std::string& Name : Arguments.Select)
	{
		const FEntity Entity = Editor.GetSession().GetScene().FindEntityByName(Name);
		if (Entity.IsNull())
		{
			PP_LOG(Editor, Error, "No entity is called '%s'", Name.c_str());
			return false;
		}
		Selected.push_back(Entity);
	}
	Editor.GetSession().SetSelection(Selected);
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
		std::fprintf(stderr, "%s already has a project; opening it\n", PathToUtf8(Arguments.Project).c_str());
		return true;
	}
	const FProjectTemplateResult Result =
		CreateProjectFromTemplate(Arguments.Project, Arguments.NewProject, Arguments.NewProjectLanguage);
	if (!Result.bSuccess)
	{
		std::fprintf(stderr, "Cannot create the project: %s\n", Result.Error.c_str());
		return false;
	}
	std::fprintf(stderr,
				 "Created project %s in %s\n",
				 Result.Project.Name.c_str(),
				 PathToUtf8(std::filesystem::absolute(Arguments.Project, Error)).c_str());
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
	FEditorInstance Instance;
	if (!Instance.Create(*Device, MakeInstanceDesc(Arguments, nullptr)) || !OpenStartScene(Instance, Arguments))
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
	const std::optional<FJson> Requests = LoadJsonFile(PathFromUtf8(Arguments.AgentCommands), &Error);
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
	else if (!SaveJsonFile(PathFromUtf8(Arguments.AgentOutput), Responses))
	{
		PP_LOG(Editor, Error, "Cannot write %s", Arguments.AgentOutput.c_str());
		return EXIT_FAILURE;
	}
	const bool bAllOk = std::all_of(
		Responses.begin(), Responses.end(), [](const FJson& Response) { return Response.value("Ok", false); });
	return bAllOk ? EXIT_SUCCESS : EXIT_FAILURE;
}

/** --export: compiles the project's code, if it has any, and exports the game; reports on standard error. */
int RunExport(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FEditorInstance Instance;
	if (!Instance.Create(*Device, MakeInstanceDesc(Arguments, nullptr)))
	{
		return EXIT_FAILURE;
	}
	FEditor& Editor = Instance.Get();
	if (!Editor.CanExportGame())
	{
		PP_LOG(Editor, Error, "The Player app is missing from the Player folder next to the editor: build it");
		return EXIT_FAILURE;
	}
	if (Editor.CanCompile() && (!Editor.Compile() || !Editor.WaitForCompile()))
	{
		PP_LOG(Editor, Error, "The code did not compile, so the game was not exported");
		return EXIT_FAILURE;
	}
	std::error_code Error;
	const FGameExportResult Result =
		Editor.ExportGame(std::filesystem::absolute(PathFromUtf8(Arguments.Export), Error));
	if (!Result.bSuccess)
	{
		return EXIT_FAILURE;
	}
	std::fprintf(
		stderr, "Exported %zu files; the game is %s\n", Result.Files.size(), PathToUtf8(Result.Executable).c_str());
	return EXIT_SUCCESS;
}

int RunScreenshot(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FEditorInstanceDesc Desc = MakeInstanceDesc(Arguments, nullptr);
	Desc.Editor.TargetFormat = nvrhi::Format::RGBA8_UNORM;
	FEditorInstance Instance;
	nvrhi::TextureHandle Target =
		Device->CreateRenderTarget(Arguments.Width, Arguments.Height, Desc.Editor.TargetFormat, "Editor Screenshot");
	if (!Target || !Instance.Create(*Device, Desc) || !OpenStartScene(Instance, Arguments))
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
	FEditorInstanceDesc Desc = MakeInstanceDesc(Arguments, Window.get());
	Desc.Editor.IniPath = (Arguments.Project / "Editor.ini").string();
	Desc.Editor.TargetFormat = Device->GetBackBufferFormat();
	Desc.bAudible = true;
	FEditorInstance Instance;
	if (!Instance.Create(*Device, Desc))
	{
		return EXIT_FAILURE;
	}
	// Problems are shown in the log panel; the editor then starts with an empty scene or no selection.
	OpenStartScene(Instance, Arguments);

	FEditor& Editor = Instance.Get();
	if (Editor.GetGameplay().HasModule() && !Editor.GetGameplay().IsModuleLoaded() && Editor.CanCompile())
	{
		// A new project, one fresh from version control, or an engine that changed since.
		Editor.Compile();
	}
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
		Window->SetCursorCaptured(Editor.WantsMouseCapture());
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
	if (!Arguments.Export.empty())
	{
		return RunExport(Arguments);
	}
	return Arguments.ScreenshotPath.empty() ? RunWindowed(Arguments) : RunScreenshot(Arguments);
}
