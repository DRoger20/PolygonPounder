// The Polygon Pounder player: runs a game, as exported games ship it.
//
//   Player                          plays the game in the executable's folder (an exported game: its Project.json)
//   Player --project DIR            plays the game of a project folder
//   ... --size WxH                  the window's size (default 1280x720)
//   ... --frames N                  closes after N frames (smoke tests)
//   ... --screenshot OUT.png        plays N frames (default 1) offscreen at 1/60 s each, at the size given, without a
//                                   window, and saves the last one
//
// The window is titled with the project's name. The game opens its start scene and runs physics, audio and C#
// scripts, as far as the build has those modules (Runtime/Game.h); scripting finds the engine's managed assembly in
// the Managed folder next to the executable. Scripts read the window's keyboard and mouse.

#include "Core/CommandLine.h"
#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Graphics/RenderDevice.h"
#include "Platform/ExecutablePath.h"
#include "Platform/Input.h"
#include "Platform/Window.h"
#include "Runtime/Game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

namespace
{
struct FArguments
{
	std::filesystem::path Project;
	std::string ScreenshotPath;
	uint32 Width = 1280;
	uint32 Height = 720;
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
		else
		{
			std::fprintf(stderr, "Usage: Player [--project DIR] [--size WxH] [--frames N] [--screenshot OUT.png]\n");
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

FGameDesc MakeGameDesc(const FArguments& Arguments, const FInputState& Input)
{
	FGameDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	Desc.EngineAssemblyDirectory = GetExecutablePath().parent_path() / "Managed";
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
	nvrhi::TextureHandle Target =
		Device->CreateRenderTarget(Arguments.Width, Arguments.Height, nvrhi::Format::RGBA8_UNORM, "Player Screenshot");
	if (!Game || !Target)
	{
		return EXIT_FAILURE;
	}
	const uint64 NumFrames = Arguments.MaxFrames > 0 ? Arguments.MaxFrames : 1;
	for (uint64 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Game->Update(1.0 / 60.0);
		if (!Game->Render(Target))
		{
			return EXIT_FAILURE;
		}
		Device->EndOffscreenFrame();
	}

	FImageData Image;
	Image.Width = Arguments.Width;
	Image.Height = Arguments.Height;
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
	// The project is read again by the game, which reports what is wrong with it; here it only names the window.
	const FProjectLoadResult Project = LoadProjectFile(Arguments.Project / FProject::FileName);
	FWindowDesc WindowDesc;
	if (Project.bSuccess && !Project.Project.Name.empty())
	{
		WindowDesc.Title = Project.Project.Name;
	}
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
	FGameDesc Desc = MakeGameDesc(Arguments, Window->GetInput());
	Desc.bAudible = true;
	std::unique_ptr<FGame> Game = FGame::Create(*Device, Desc);
	if (!Game)
	{
		return EXIT_FAILURE;
	}

	double LastTime = FWindow::GetTimeSeconds();
	for (uint64 Frame = 0; !Window->ShouldClose() && (Arguments.MaxFrames == 0 || Frame < Arguments.MaxFrames); ++Frame)
	{
		Window->PollEvents();
		const double Now = FWindow::GetTimeSeconds();
		Game->Update(Now - LastTime);
		LastTime = Now;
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
	FArguments Arguments;
	if (!ParseArguments(Argc, Argv, Arguments))
	{
		return EXIT_FAILURE;
	}
	return Arguments.ScreenshotPath.empty() ? RunWindowed(Arguments) : RunScreenshot(Arguments);
}
