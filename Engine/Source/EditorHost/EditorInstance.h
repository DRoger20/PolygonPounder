#pragma once

#include "Editor/Editor.h"

#include <filesystem>
#include <memory>
#include <string>

class FRenderDevice;
class FWindow;

struct FEditorInstanceDesc
{
	/** The editor's settings; PlaySystems is replaced by the instance's (physics, audio and the game's code). */
	FEditorDesc Editor;
	/** The window the editor draws into, for the system's file dialogs in front of it; null offscreen. */
	FWindow* Window = nullptr;
	/** Plays sound on the audio device; otherwise sounds are mixed silently. */
	bool bAudible = false;
	/** The folder of the engine's managed assembly (PolygonPounder.Scripting.dll); the app's is Managed next to it. */
	std::filesystem::path EngineAssemblyDirectory;
	/** The dotnet command that builds the project's scripts: a bare name is looked up on the PATH. */
	std::string DotNet = "dotnet";
	/**
	 * Lets builds of C# and C++ code (Editor.GameBuild) leave MSBuild's worker nodes and the C# compiler server
	 * running, so the next build is faster. Tests turn it off, so that no process outlives them.
	 */
	bool bKeepBuildServers = true;
};

/**
 * The editor with the modules its play mode uses, as the Editor app runs it, so tests can run the same thing. Those
 * the build has (PP_WITH_PHYSICS, PP_WITH_AUDIO, PP_WITH_SCRIPTING) are created with the editor and live as long as
 * it does: the audio engine, because sound assets load through it, and the script host, because .NET starts once
 * per process; it only exists for projects with scripts. The project's Project.json names the start scene, the C++
 * code, the script assemblies the host loads (those not built yet load after their first build), and the C# project the
 * editor's Compile builds, against the engine assembly (ScriptEngineAssemblyProperty). Teardown goes in dependency
 * order: play stops, the script host goes (it uses the editor's types and assets), then the editor, then the audio
 * engine.
 */
class FEditorInstance
{
public:
	FEditorInstance();
	~FEditorInstance();

	FEditorInstance(const FEditorInstance&) = delete;
	FEditorInstance& operator=(const FEditorInstance&) = delete;

	/** Creates the editor and connects the modules to it; false (after logging why) if the editor cannot be created. */
	bool Create(FRenderDevice& Device, FEditorInstanceDesc Desc);

	/** Valid after a successful Create. */
	FEditor& Get();

	/** The scene the project opens with, if it names one. */
	const std::string& GetStartScene() const;

	/** True if C# scripts run in play mode: the project and the build have scripting, and the .NET runtime started. */
	bool HasScripting() const;

	/** Passes the window's input on to the game's code while the game has the viewport, and nothing otherwise. Every
	 * frame. */
	void UpdateGameInput(const FInputState& WindowInput);

private:
	struct FImpl;
	std::unique_ptr<FImpl> Impl;
};
