// The Polygon Pounder player: runs a game, as exported games ship it.
//
//   Player                          plays the game in the executable's folder (an exported game: its Project.json)
//   Player --project DIR            plays the game of a project folder
//   ... --size WxH                  the window's size, instead of the project's
//   ... --windowed                  opens a window even if the project asks for fullscreen
//   ... --frames N                  closes after N frames (smoke tests)
//   ... --screenshot OUT.png        plays N frames (default 1) offscreen at 1/60 s each, at the window's size, without
//                                   a window, and saves the last one
//
// The window is set up as Project.json's "Window" says (Core/Project.h): its title (the project's name by default),
// size, fullscreen and whether it can be resized; its icon is the project's (Core/ProjectIcon.h). The game opens its
// start scene and runs physics, audio and C# scripts, as far as the build has those modules (Runtime/Game.h); scripting
// finds the engine's managed assembly in the Managed folder next to the executable, and runs the .NET in the DotNet
// folder there, which exports put there, or without one the installed .NET. Scripts read the window's keyboard and
// mouse, and the game ends when the window is closed or a script calls Application.Quit. On Windows it opens no console
// window; started from a terminal, it writes its log there.

#include "Core/CommandLine.h"
#include "Core/GameExport.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectIcon.h"
#include "Graphics/RenderDevice.h"
#include "Platform/Console.h"
#include "Platform/ExecutablePath.h"
#include "Platform/Input.h"
#include "Platform/VulkanDriver.h"
#include "Platform/Window.h"
#include "Runtime/Game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>

namespace
{
struct FArguments
{
	std::filesystem::path Project;
	std::string ScreenshotPath;
	/** From --size; 0 for the project's. */
	uint32 Width = 0;
	uint32 Height = 0;
	bool bWindowed = false;
	uint64 MaxFrames = 0;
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
		else if (std::strcmp(Argument, "--windowed") == 0)
		{
			Out.bWindowed = true;
		}
		else
		{
			std::fprintf(
				stderr,
				"Usage: Player [--project DIR] [--size WxH] [--windowed] [--frames N] [--screenshot OUT.png]\n");
			return false;
		}
	}
	if (Out.Project.empty())
	{
		// An exported game: the project is the executable's folder.
		Out.Project = GetExecutablePath().parent_path();
	}
	return true;
}

/**
 * The window the project asks for (its Project.json is read again by the game, which reports what is wrong with it),
 * with the command line's changes, and titled with the project's name unless it names a title.
 */
FWindowDesc MakeWindowDesc(const FArguments& Arguments)
{
	const FProjectLoadResult Loaded = LoadProjectFile(Arguments.Project / FProject::FileName);
	const FProjectWindow Settings = Loaded.bSuccess ? Loaded.Project.Window : FProjectWindow{};
	FWindowDesc Desc;
	std::string IconProblem;
	if (const std::optional<FImageData> Icon = LoadProjectIcon(Arguments.Project, Loaded.Project, IconProblem))
	{
		Desc.Icon = MakeIconImages(*Icon);
	}
	if (!IconProblem.empty())
	{
		PP_LOG(Player, Warning, "%s", IconProblem.c_str());
	}
	if (!Settings.Title.empty())
	{
		Desc.Title = Settings.Title;
	}
	else if (Loaded.bSuccess && !Loaded.Project.Name.empty())
	{
		Desc.Title = Loaded.Project.Name;
	}
	Desc.Width = Arguments.Width > 0 ? static_cast<int32>(Arguments.Width) : Settings.Width;
	Desc.Height = Arguments.Height > 0 ? static_cast<int32>(Arguments.Height) : Settings.Height;
	Desc.bResizable = Settings.bResizable;
	Desc.bFullscreen = Settings.bFullscreen && !Arguments.bWindowed;
	return Desc;
}

FGameDesc MakeGameDesc(const FArguments& Arguments, const FInputState& Input)
{
	FGameDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	const std::filesystem::path Folder = GetExecutablePath().parent_path();
	Desc.EngineAssemblyDirectory = Folder / "Managed";
	std::error_code Error;
	if (std::filesystem::is_directory(Folder / GameDotNetFolderName, Error))
	{
		Desc.DotNetRoot = Folder / GameDotNetFolderName;
	}
	Desc.Input = &Input;
	return Desc;
}

int RunScreenshot(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	const FInputState NoInput;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, MakeGameDesc(Arguments, NoInput));
	const FWindowDesc Window = MakeWindowDesc(Arguments);
	const uint32 Width = static_cast<uint32>(Window.Width);
	const uint32 Height = static_cast<uint32>(Window.Height);
	nvrhi::TextureHandle Target =
		Device->CreateRenderTarget(Width, Height, nvrhi::Format::RGBA8_UNORM, "Player Screenshot");
	if (!Game || !Target)
	{
		return EXIT_FAILURE;
	}
	// Up to N frames: a game that quits sooner is shown as it was in its last frame.
	const uint64 NumFrames = Arguments.MaxFrames > 0 ? Arguments.MaxFrames : 1;
	for (uint64 Frame = 0; Frame < NumFrames && (Frame == 0 || !Game->IsQuitRequested()); ++Frame)
	{
		Game->Update(1.0 / 60.0);
		if (!Game->Render(Target))
		{
			return EXIT_FAILURE;
		}
		Device->EndOffscreenFrame();
	}

	FImageData Image;
	Image.Width = Width;
	Image.Height = Height;
	if (!Device->ReadbackTexture(Target, Image.Pixels) || !SavePng(Arguments.ScreenshotPath, Image))
	{
		PP_LOG(Player, Error, "Cannot write %s", Arguments.ScreenshotPath.c_str());
		return EXIT_FAILURE;
	}
	if (Device->GetErrorCount() != 0)
	{
		PP_LOG(Player, Error, "%u graphics errors were reported", Device->GetErrorCount());
		return EXIT_FAILURE;
	}
	std::fprintf(stderr, "Wrote %s\n", Arguments.ScreenshotPath.c_str());
	return EXIT_SUCCESS;
}

int RunWindowed(const FArguments& Arguments)
{
	std::unique_ptr<FWindow> Window = FWindow::Create(MakeWindowDesc(Arguments));
	if (!Window)
	{
		return EXIT_FAILURE;
	}
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{}, Window.get());
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FGameDesc Desc = MakeGameDesc(Arguments, Window->GetInput());
	Desc.bAudible = true;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	if (!Game)
	{
		return EXIT_FAILURE;
	}

	double LastTime = FWindow::GetTimeSeconds();
	for (uint64 Frame = 0; !Window->ShouldClose() && !Game->IsQuitRequested() &&
						   (Arguments.MaxFrames == 0 || Frame < Arguments.MaxFrames);
		 ++Frame)
	{
		Window->PollEvents();
		const double Now = FWindow::GetTimeSeconds();
		Game->Update(Now - LastTime);
		LastTime = Now;
		Window->SetCursorCaptured(Game->WantsMouseCapture());
		// Skipped while the window is minimised: there is no backbuffer to draw into.
		if (Device->BeginFrame())
		{
			Game->Render(Device->GetBackBuffer());
			Device->Present();
		}
	}
	return EXIT_SUCCESS;
}
} // namespace

int main(int Argc, char** Argv)
{
	AttachParentConsole();
	UseOwnVulkanDriver(GetExecutablePath().parent_path());
	FArguments Arguments;
	if (!ParseArguments(Argc, Argv, Arguments))
	{
		return EXIT_FAILURE;
	}
	return Arguments.ScreenshotPath.empty() ? RunWindowed(Arguments) : RunScreenshot(Arguments);
}
