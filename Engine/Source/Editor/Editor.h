#pragma once

#include "Core/AssetManager.h"
#include "Core/GameExport.h"
#include "Core/Reflection.h"
#include "Core/System.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Editor/ScriptBuild.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Platform/Input.h"
#include "Ui/FileDialog.h"
#include "Ui/UiContext.h"

#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class FWindow;

/**
 * Adds the systems a scene runs in play mode (physics, scripts, audio, game systems) to Loop, in the order they run.
 * Called with the scene when Play starts. When play stops, the loop is destroyed, its systems newest first, before the
 * scene is restored, so systems can let go of the scene (and of each other) in their destructors.
 */
using FPlaySystemsFactory = std::function<void(FScene& Scene, FEngineLoop& Loop)>;

/** Shows a file dialog (blocking until the user is done), such as ShowOpenFileDialog. */
using FFileDialogFunction = std::function<FFileDialogChoice(const FFileDialogDesc& Desc)>;

/** The file dialogs the editor uses: scene files to open and to save to, and the folder to export a game to. */
struct FEditorFileDialogs
{
	FFileDialogFunction Open;
	FFileDialogFunction Save;
	/** Chooses a folder (ShowPickFolderDialog); without it, Export Game asks for a typed path. */
	FFileDialogFunction PickFolder;
};

struct FEditorDesc
{
	/** The project folder: the content browser shows it and asset references are relative to it. */
	std::filesystem::path ProjectRoot;
	/** Where the window layout is kept between runs; empty keeps nothing (tests, screenshots). */
	std::string IniPath;
	/** The format of the frames passed to Frame (the swapchain's, or an offscreen target's). */
	nvrhi::Format TargetFormat = nvrhi::Format::RGBA8_UNORM;
	/** The systems play mode runs. Without any, playing only shows the scene as the game starts it. */
	FPlaySystemsFactory PlaySystems;
	/** The Player app a game export copies (Core/GameExport.h); without one, games cannot be exported. */
	std::filesystem::path PlayerExecutable;
};

/**
 * The scene editor: a docked layout of the hierarchy, inspector, viewport, content browser and log panels under File
 * and Edit menus, with play controls in the menu bar. It owns everything it needs: the type registry (engine types),
 * the asset manager for the project, a renderer, the UI context and the session. While it exists, engine log messages
 * go to its log panel (warnings and errors are also written to stderr).
 *
 * Scene files are chosen with the system's file dialogs when the application provides them (SetFileDialogs), and
 * otherwise, or when a dialog cannot be shown, by typing a project relative path. Changes are confirmed before they
 * would be lost.
 *
 * With a build command (SetScriptBuild), Ctrl+B builds the scripts in the background, logging the output, and reloads
 * them when the build succeeds.
 *
 * With scripting (SetScripting), the inspector lists each script's fields, and scripts reload when their assemblies
 * change on disk or on Ctrl+R (Scripts menu), also while playing.
 *
 * Play mode runs the scene's systems (FEditorDesc::PlaySystems) every frame, on the scene being edited, while the
 * panels keep showing and editing it live; Stop brings the scene back as it was (FEditorSession::BeginPlay). Files
 * cannot be saved, opened or created while playing, and opening or creating one stops play first.
 */
class FEditor
{
public:
	/**
	 * Window may be null to render offscreen (tests, --screenshot): the UI then gets no input but what the caller
	 * queues on ImGui::GetIO(). Returns nullptr (after logging why) if the renderer or UI cannot be created.
	 */
	static std::unique_ptr<FEditor> Create(FRenderDevice& Device, FWindow* Window, const FEditorDesc& Desc);

	~FEditor();

	FEditor(const FEditor&) = delete;
	FEditor& operator=(const FEditor&) = delete;

	/**
	 * Builds and draws one editor frame into Target (cleared first), which must have the format given at creation.
	 * End the frame as any other: Present for a swapchain image, FRenderDevice::EndOffscreenFrame for an offscreen one.
	 */
	void Frame(double DeltaSeconds, nvrhi::ITexture* Target);

	/** Asks to quit; with unsaved changes the user confirms first. */
	void RequestQuit();

	/** True once the user chose to quit (and confirmed losing unsaved changes, if any). */
	bool WantsToQuit() const { return bWantsToQuit; }

	/** Opens a scene file (absolute, or relative to the project), logging why if it cannot. */
	bool OpenScene(const std::filesystem::path& Path);

	// ---- Play mode (Ctrl+P plays and stops, Ctrl+Shift+P pauses) ----

	/** Starts playing the scene; false if already playing. */
	bool Play();

	/** Stops playing, destroys the play systems and restores the scene; false if not playing. */
	bool Stop();

	bool IsPlaying() const { return PlayLoop != nullptr; }

	/** Pausing keeps the play systems but stops running them. Only while playing. */
	void SetPaused(bool bInPaused);
	bool IsPaused() const { return bPaused; }

	/** While paused: the next frame runs the systems for one fixed time step. */
	void StepFrame();

	/** Frames the play systems have run since Play (0 when not playing). */
	uint64 GetPlayFrameCount() const { return PlayLoop != nullptr ? PlayLoop->GetFrameCount() : 0; }

	/**
	 * Runs the play systems for NumFrames frames of DeltaSeconds each, paused or not, without drawing anything (the
	 * agent API steps play this way). False if not playing. If the game quits, play stops and no more frames run.
	 */
	bool RunPlayFrames(uint32 NumFrames, double DeltaSeconds);

	/**
	 * The keyboard and mouse the game (its scripts) reads. A windowed application makes it Follow the window while
	 * WantsGameInput; the agent API sets it directly. RunPlayFrames starts a new input frame after each frame it runs,
	 * so a key set down shows as pressed in exactly one frame.
	 */
	FInputState& GetGameInput() { return GameInput; }

	/** The time step of the play systems' fixed updates, in seconds. */
	static constexpr double PlayFixedDeltaSeconds = 1.0 / 60.0;

	/**
	 * True while the game should get keyboard and mouse input: it plays and the viewport has focus (the editor's own
	 * keys stand aside meanwhile). Applications pass input to scripts only then (FInputState::Follow).
	 */
	bool WantsGameInput() const { return IsPlaying() && Viewport.IsFocused(); }

	// ---- Scripting ----

	/** Connects C# scripting (null disconnects it); it must outlive the editor or be disconnected first. */
	void SetScripting(IEditorScripting* InScripting) { Scripting = InScripting; }
	IEditorScripting* GetScripting() const { return Scripting; }

	/** Reloads the script assemblies (the running scripts too, while playing); false without scripting or on failure.
	 */
	bool ReloadScripts();

	/** How often the editor asks scripting whether the assemblies changed on disk, in seconds. */
	static constexpr double ScriptWatchSeconds = 1.0;

	/**
	 * The command that builds the game's script assemblies, such as dotnet build on the project's script project
	 * (FProject::ScriptProject). An empty Program means there is none, which is the default.
	 */
	void SetScriptBuild(FProcessDesc InCommand) { ScriptBuildCommand = std::move(InCommand); }

	/**
	 * The dialogs that choose scene files (both or neither). Without them, the default, Open and Save As ask for a
	 * typed path. They are shown at the end of a frame, after it is drawn, since they block until the user is done.
	 */
	void SetFileDialogs(FEditorFileDialogs InDialogs) { FileDialogs = std::move(InDialogs); }
	bool CanBuildScripts() const { return !ScriptBuildCommand.Program.empty(); }

	/**
	 * Starts building the scripts in the background (Ctrl+B); later frames log its output, and when it succeeds the
	 * scripts reload (while playing, the running ones too). False if there is no build command, a build is running
	 * already, or the command cannot be started (logged).
	 */
	bool BuildScripts();
	bool IsBuildingScripts() const { return ScriptBuild != nullptr; }
	void CancelScriptBuild();

	/**
	 * Waits for the running script build to finish (logging its output and reloading the scripts as frames would),
	 * and returns whether the last build succeeded; false if no build ever ran.
	 */
	bool WaitForScriptBuild();

	// ---- Game export ----

	/** True if games can be exported: the editor knows the Player app (FEditorDesc::PlayerExecutable). */
	bool CanExportGame() const { return !PlayerExecutable.empty(); }

	/**
	 * Exports the project's game into Folder (absolute, or relative to the project; see ExportGame in
	 * Core/GameExport.h) and logs the outcome. The files on disk are exported: a warning in the result (and the log)
	 * says when the open scene has unsaved changes, which the game does not get.
	 */
	FGameExportResult ExportGame(const std::filesystem::path& Folder);

	/** File > Export Game...: asks for the folder (a dialog after this frame, or a typed path), then exports to it. */
	void RequestExportGame();

	FEditorSession& GetSession() { return *Session; }
	FEditorLog& GetLog() { return Log; }
	FRenderer& GetRenderer() { return *Renderer; }
	FRenderDevice& GetDevice() { return Device; }
	FAssetManager& GetAssets() { return Assets; }
	const FTypeRegistry& GetTypes() const { return Types; }
	FViewportPanel& GetViewport() { return Viewport; }
	FContentBrowser& GetContentBrowser() { return ContentBrowser; }
	FUiContext& GetUi() { return *Ui; }

private:
	/** What to do once the user has agreed to lose unsaved changes. */
	enum class EPendingAction : uint8
	{
		None,
		New,
		Open,
		Quit,
	};

	FEditor(FRenderDevice& InDevice, const FEditorDesc& Desc);

	void DrawMenuBar();
	/** Runs one frame of the play systems; when the game asks to quit (FEngineLoop::RequestQuit), play stops. */
	void TickPlay(double DeltaSeconds);
	/** Logs what the running build wrote; reloads the scripts once it has succeeded. */
	void UpdateScriptBuild();
	void DrawPlayControls();
	void DrawDockSpace();
	void DrawPopups();
	/** Runs Action now, or after asking when the scene has unsaved changes. */
	void RunOrConfirm(EPendingAction Action);
	void RunAction(EPendingAction Action);
	void Save();
	/** Saves to File, which becomes the scene's file, and logs the outcome. */
	void SaveAs(const std::filesystem::path& File);
	/** Asks for a scene file to open or to save to: a dialog after this frame, or the typed path prompt. */
	void RequestSceneFile(bool bSave);
	/** Shows the dialog RequestSceneFile asked for, if any. */
	void RunFileDialog();
	/** Clipboard operations on the selection; the clipboard holds prefab text (FEditorSession::CopyEntity). */
	void CopySelection();
	void CutSelection();
	/** Pastes next to the selection (under its parent), or at the root; problems are logged. */
	void PasteClipboard();
	std::filesystem::path ResolveProjectPath(const std::string& Path) const;

	FRenderDevice& Device;
	FEditorLog Log;
	FTypeRegistry Types;
	FAssetManager Assets;
	std::unique_ptr<FRenderer> Renderer;
	std::unique_ptr<FUiContext> Ui;
	std::unique_ptr<FEditorSession> Session;
	FViewportPanel Viewport;
	FContentBrowser ContentBrowser;
	FPlaySystemsFactory PlaySystems;
	/** The play systems, while playing. Declared after the session so it goes first. */
	std::unique_ptr<FEngineLoop> PlayLoop;
	bool bPaused = false;
	bool bStepRequested = false;
	IEditorScripting* Scripting = nullptr;
	FInputState GameInput;
	double SecondsSinceScriptWatch = 0.0;
	FProcessDesc ScriptBuildCommand;
	std::unique_ptr<FScriptBuild> ScriptBuild;
	std::optional<bool> bLastScriptBuildSucceeded;

	EPendingAction PendingAction = EPendingAction::None;
	/** Popups to open this frame (ImGui opens popups from the same ID stack that draws them). */
	bool bOpenConfirm = false;
	bool bOpenPathPrompt = false;
	FEditorFileDialogs FileDialogs;
	/** A dialog to show after the frame: none, or one to open (false) or save to (true). */
	std::optional<bool> PendingDialogSaves;
	/** The path prompt saves (Save As) rather than opens. */
	bool bPromptSaves = false;
	std::string PromptPath;
	std::filesystem::path SceneToOpen;
	std::filesystem::path PlayerExecutable;
	/** The folder dialog for an export is shown after this frame. */
	bool bPendingExportDialog = false;
	bool bOpenExportPrompt = false;
	/** The typed export folder; it starts as the last folder exported to. */
	std::string ExportPath = "Export";
	bool bWantsToQuit = false;
};
