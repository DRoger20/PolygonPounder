// The Polygon Pounder scene editor.
//
//   Editor [--project DIR] [--scene FILE]   opens a window on the project (default: the working directory)
//   ... --screenshot OUT.png [--size WxH] [--frames N]
//                                           renders N editor frames offscreen (no window needed) and saves the last
//   ... --frames N                          closes the window after N frames (smoke tests)
//   ... --select NAME                       selects the first entity called NAME (its gizmo shows in screenshots)
//   ... --play                              starts in play mode (screenshots then show the scene N frames in)
//
// FILE is relative to the project folder. Play mode runs physics and audio when the build has those modules.

#include "Core/ImageIO.h"
#include "Core/Log.h"
#include "Editor/Editor.h"
#include "Graphics/RenderDevice.h"
#include "Platform/Window.h"

#if PP_EDITOR_WITH_PHYSICS
#include "Physics/PhysicsWorld.h"
#endif
#if PP_EDITOR_WITH_AUDIO
#include "Audio/AudioAssets.h"
#include "Audio/AudioEngine.h"
#endif

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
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
};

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

/** The engine modules this build has that outlive play sessions. Create it before the editor, so it goes after. */
struct FModules
{
#if PP_EDITOR_WITH_AUDIO
	std::unique_ptr<FAudioEngine> Audio;
#endif
};

/** Connects the modules to a new editor: sound assets load through the audio engine (silent without bAudible). */
void ConnectModules(FModules& Modules, FEditor& Editor, bool bAudible)
{
#if PP_EDITOR_WITH_AUDIO
	FAudioEngineDesc AudioDesc;
	AudioDesc.bUseDevice = bAudible;
	Modules.Audio = FAudioEngine::Create(AudioDesc);
	if (Modules.Audio)
	{
		RegisterAudioAssets(Editor.GetAssets(), *Modules.Audio);
	}
#else
	(void)Modules;
	(void)Editor;
	(void)bAudible;
#endif
}

/** Play mode's systems: physics, then audio, as far as the build has them. */
FPlaySystemsFactory MakePlaySystems(FModules& Modules)
{
	return [&Modules](FScene& Scene, FEngineLoop& Loop)
	{
		(void)Scene;
		(void)Modules;
		(void)Loop;
#if PP_EDITOR_WITH_PHYSICS
		if (std::unique_ptr<FPhysicsWorld> World = FPhysicsWorld::Create())
		{
			Loop.AddSystem(std::make_unique<FPhysicsSystem>(std::move(World)));
		}
#endif
#if PP_EDITOR_WITH_AUDIO
		if (Modules.Audio)
		{
			Loop.AddSystem(std::make_unique<FPlayAudioSystem>(*Modules.Audio));
		}
#endif
	};
}

std::filesystem::path FromUtf8(const std::string& Text)
{
	return std::filesystem::path(std::u8string(Text.begin(), Text.end()));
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
		else
		{
			std::fprintf(stderr,
						 "Usage: Editor [--project DIR] [--scene FILE] [--select NAME] [--play] [--screenshot OUT.png "
						 "[--size WxH]] [--frames N]\n");
			return false;
		}
	}
	if (Out.Project.empty())
	{
		Out.Project = std::filesystem::current_path();
	}
	return true;
}

/** Opens the scene, selects and plays as the arguments ask; false (after logging) if opening or selecting fails. */
bool OpenStartScene(FEditor& Editor, const FArguments& Arguments)
{
	if (!Arguments.Scene.empty() && !Editor.OpenScene(FromUtf8(Arguments.Scene)))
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

int RunScreenshot(const FArguments& Arguments)
{
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	FModules Modules;
	FEditorDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	Desc.TargetFormat = nvrhi::Format::RGBA8_UNORM;
	Desc.PlaySystems = MakePlaySystems(Modules);
	std::unique_ptr<FEditor> Editor = FEditor::Create(*Device, nullptr, Desc);
	nvrhi::TextureHandle Target =
		Device->CreateRenderTarget(Arguments.Width, Arguments.Height, Desc.TargetFormat, "Editor Screenshot");
	if (!Editor || !Target)
	{
		return EXIT_FAILURE;
	}
	ConnectModules(Modules, *Editor, false);
	if (!OpenStartScene(*Editor, Arguments))
	{
		return EXIT_FAILURE;
	}
	// Docking settles over the first frames, so a few are drawn before the one that is saved.
	const uint64 NumFrames = Arguments.MaxFrames > 0 ? Arguments.MaxFrames : 3;
	for (uint64 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Editor->Frame(1.0 / 60.0, Target);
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
	FModules Modules;
	FEditorDesc Desc;
	Desc.ProjectRoot = Arguments.Project;
	Desc.IniPath = (Arguments.Project / "Editor.ini").string();
	Desc.TargetFormat = Device->GetBackBufferFormat();
	Desc.PlaySystems = MakePlaySystems(Modules);
	std::unique_ptr<FEditor> Editor = FEditor::Create(*Device, Window.get(), Desc);
	if (!Editor)
	{
		return EXIT_FAILURE;
	}
	ConnectModules(Modules, *Editor, true);
	// Problems are shown in the log panel; the editor then starts with an empty scene or no selection.
	OpenStartScene(*Editor, Arguments);

	double LastTime = FWindow::GetTimeSeconds();
	for (uint64 Frame = 0; !Editor->WantsToQuit() && (Arguments.MaxFrames == 0 || Frame < Arguments.MaxFrames); ++Frame)
	{
		Window->PollEvents();
		if (Window->ShouldClose())
		{
			// Closing the window is a quit request like any other: unsaved changes are confirmed first.
			Window->CancelClose();
			Editor->RequestQuit();
		}
		const double Now = FWindow::GetTimeSeconds();
		const double DeltaSeconds = Now - LastTime;
		LastTime = Now;
		if (!Device->BeginFrame())
		{
			continue;
		}
		Editor->Frame(DeltaSeconds, Device->GetBackBuffer());
		Device->Present();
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
