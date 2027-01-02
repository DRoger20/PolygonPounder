#pragma once

#include "Core/Animation.h"
#include "Core/AssetManager.h"
#include "Core/GameExport.h"
#include "Core/LevelLoader.h"
#include "Core/NavigationTypes.h"
#include "Core/PhysicsTypes.h"
#include "Core/Reflection.h"
#include "Core/System.h"
#include "Editor/AnimationPanel.h"
#include "Editor/CodeBuild.h"
#include "Editor/EditorGameplay.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorMaterials.h"
#include "Editor/ContentBrowser.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Editor/GameBuild.h"
#include "Editor/LandscapePanel.h"
#include "Editor/BlueprintEditor.h"
#include "Editor/MaterialEditor.h"
#include "Editor/PlaceActors.h"
#include "Editor/ProjectSettingsPanel.h"
#include "Editor/Thumbnails.h"
#include "Gameplay/ClassTemplate.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Platform/Input.h"
#include "Ui/FileDialog.h"
#include "Ui/UiContext.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class FWindow;

/**
 * Adds the systems a scene runs in play mode (physics, scripts, audio, game systems) to Loop, in the order they run.
 * Called with the scene when Play starts. When play stops, the loop is destroyed, its systems newest first, before the
 * scene is restored, so systems can let go of the scene (and of each other) in their destructors.
 */
using FPlaySystemsFactory = std::function<void(FScene& Scene, FEngineLoop& Loop)>;

/**
 * The main toolbar, a bar of its own below the menus (an ImGui window of this name): Save, then Compile and the play
 * buttons in the middle. The play buttons are icons, with these ImGui ids in the toolbar's window: Play, or while
 * playing Pause (Resume while paused), Step and Stop.
 */
inline constexpr const char* MainToolbarName = "##MainToolbar";
inline constexpr const char* ToolbarBackId = "###Back";
inline constexpr const char* ToolbarPlayId = "##Play";
inline constexpr const char* ToolbarPauseId = "##Pause";
inline constexpr const char* ToolbarResumeId = "##Resume";
inline constexpr const char* ToolbarStepId = "##Step";
inline constexpr const char* ToolbarStopId = "##Stop";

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
	/** Called when Play starts a game, before its systems are made; not when the game changes the scene. */
	std::function<void()> PlayStarting;
	/**
	 * Makes what finds ways over the scene's nav mesh, with the shapes of the renderer's meshes; it is asked for one
	 * once. Without it, or if it makes none, the editor shows no nav mesh and finds no paths.
	 */
	std::function<std::unique_ptr<INavigationSystem>(const FRenderer&)> Navigation;
	/**
	 * Makes what the particles of the edited scene collide with, with the shapes of the renderer's meshes; it is asked
	 * for one once there are some that collide. It only ever follows the scene (IPhysicsWorld::Follow).
	 */
	std::function<std::unique_ptr<IPhysicsWorld>(const FRenderer&)> PreviewPhysics;
	/** The Player app a game export copies (Core/GameExport.h); without one, games cannot be exported. */
	std::filesystem::path PlayerExecutable;
	/** The installed .NET, whose runtime exports of games with C# scripts get (FGameExportDesc::DotNetRoot). */
	std::filesystem::path DotNetRoot;
	/** How to compile the game's C++ code and materials; by default they cannot be compiled, only loaded. */
	FGameBuildSettings GameBuild;
	/**
	 * Called with the project's settings when they changed in the Project Settings window, for what uses them outside
	 * of the game. Play mode's systems are made with the settings of the moment anyway.
	 */
	std::function<void(const FProject& Project)> ProjectChanged;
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
 * The game's code is C++ (SetGameModule), C# scripts (SetScripting, SetScriptBuild), or both. Ctrl+B compiles it in the
 * background, logging the output, and loads it when that succeeds; it is also loaded when its files change on disk, and
 * on Ctrl+R. While playing, scripts are replaced as they run, and C++ code once play stops (FEditorGameplay). The
 * inspector lists the classes there are, and each one's properties.
 *
 * Play mode runs the scene's systems (FEditorDesc::PlaySystems) every frame, on the scene being edited, while the
 * panels keep showing and editing it live; Stop brings the scene back as it was (FEditorSession::BeginPlay). Files
 * cannot be saved, opened or created while playing, and opening or creating one stops play first. A game that opens
 * another level plays on in that one, which the panels then show, until Stop; when it comes back to the edited scene,
 * that starts as it was at Play, with changes that are not saved yet.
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
	/** Whether the game has paused itself (UWorld::SetGamePaused, Application.IsPaused): its frames still run. */
	bool IsGamePaused() const { return PlayLoop != nullptr && PlayLoop->IsPaused(); }

	/** While paused: the next frame runs the systems for one fixed time step. */
	void StepFrame();

	/** The scene that plays, as a path inside the project; empty if it was never saved, and when not playing. */
	std::string GetPlayScenePath() const { return PlayLoop != nullptr ? PlayLoop->GetScenePath() : std::string(); }

	/** Frames the play systems have run since Play (0 when not playing). */
	uint64 GetPlayFrameCount() const { return PlayLoop != nullptr ? PlayLoop->GetFrameCount() : 0; }

	/**
	 * Runs the play systems for NumFrames frames of DeltaSeconds each, paused or not, without drawing anything (the
	 * agent API steps play this way). False if not playing. If the game quits, play stops and no more frames run.
	 */
	bool RunPlayFrames(uint32 NumFrames, double DeltaSeconds);

	/**
	 * The keyboard and mouse the game reads. A windowed application updates it from the window's every frame
	 * (UpdateGameInput); the agent API sets it directly. RunPlayFrames starts a new input frame after each frame it
	 * runs, so a key set down shows as pressed in exactly one frame.
	 */
	FInputState& GetGameInput() { return GameInput; }

	/**
	 * Gives the game the window's input while WantsGameInput, and none otherwise. The viewport's image is its screen,
	 * as the window is an exported game's: the cursor is measured from its top left.
	 */
	void UpdateGameInput(const FInputState& WindowInput);

	/** The time step of the play systems' fixed updates, in seconds. */
	static constexpr double PlayFixedDeltaSeconds = 1.0 / 60.0;

	/**
	 * True while the game should get keyboard and mouse input: it plays and the viewport has focus (the editor's own
	 * keys stand aside meanwhile), the editor camera is not flying, and the mouse is captured if the game wants it so.
	 * UpdateGameInput passes input to the game only then.
	 */
	bool WantsGameInput() const;

	/**
	 * True while the mouse is the game's, as in Unreal's Play In Editor: the game asks for it (its player controller
	 * does not show the cursor), it plays unpaused, and the viewport looks through its camera. Starting to play
	 * captures the mouse, Shift+F1 frees it, and a click in the viewport captures it again; pausing, stopping, looking
	 * through the editor camera and the window losing focus free it too. Applications capture the window's cursor
	 * meanwhile (FWindow::SetCursorCaptured); the editor's UI ignores the mouse.
	 */
	bool WantsMouseCapture() const;

	// ---- The game's code ----

	/**
	 * Names the project's C++ code (FProject::GameModule; empty for none) and loads it, if it is compiled. Not while
	 * playing.
	 */
	void SetGameModule(const std::string& Name);

	/** The game's C++ code and the classes there are. */
	FEditorGameplay& GetGameplay() { return Gameplay; }
	/** Whether the project has anything that ReloadCode loads: C++ code, scripts or Blueprints. */
	bool HasCode() const
	{
		return Gameplay.HasModule() || Scripting != nullptr || !Gameplay.GetBlueprints().GetFiles().empty();
	}

	/**
	 * Writes a new C++ class into the project's source folder (CreateGameplayClass), after preparing the project for
	 * C++ code if it has none yet (AddGameModuleToProject). Parent is the name of the class it derives from. The class
	 * exists once the code is compiled. Problems are logged too.
	 */
	FClassTemplateResult CreateClass(std::string_view Name, std::string_view Parent);

	/** Tools > New C++ Class...: asks for the name and the parent, creates the class, and compiles. */
	void RequestNewClass() { bOpenNewClass = true; }

	/** The window that changes the project's settings (Edit > Project Settings...). */
	FProjectSettingsPanel& GetProjectSettings() { return ProjectSettings; }

	/** Connects C# scripting (null disconnects it); it must outlive the editor or be disconnected first. */
	void SetScripting(IEditorScripting* InScripting) { Scripting = InScripting; }
	IEditorScripting* GetScripting() const { return Scripting; }

	/**
	 * Loads the game's code again: the C++ module, the Blueprints and the script assemblies. While playing, running
	 * scripts are replaced, and the others wait until play stops. False if some of it cannot be loaded, or if there is
	 * none.
	 */
	bool ReloadCode();

	/** How often the editor looks whether the game's code changed on disk, in seconds. */
	static constexpr double CodeWatchSeconds = 1.0;
	/** How often it looks whether the files of prefabs have changed that the scene has instances of. */
	static constexpr double PrefabWatchSeconds = 1.0;
	/** And how often whether those of materials have. */
	static constexpr double MaterialWatchSeconds = 1.0;

	/**
	 * The command that builds the game's script assemblies, such as dotnet build on the project's script project
	 * (FProject::ScriptProject). An empty Program means there is none, which is the default.
	 */
	void SetScriptBuild(FProcessDesc InCommand) { ScriptBuildCommand = std::move(InCommand); }

	/** True if the project has code that this editor knows how to compile. */
	bool CanCompile() const { return CanCompileCpp() || !ScriptBuildCommand.Program.empty(); }

	/**
	 * Starts compiling the game's code in the background (Ctrl+B), C++ first, then the scripts; later frames log the
	 * output, and when it succeeds the code is loaded (ReloadCode). False if there is nothing to compile, it is being
	 * compiled already, or the build cannot be started (logged).
	 */
	bool Compile();
	bool IsCompiling() const { return CodeBuild != nullptr; }
	void CancelCompile();

	/**
	 * Waits until the running build has finished (logging its output and loading the code as frames would), and returns
	 * whether the last build succeeded; false if no build ever ran.
	 */
	bool WaitForCompile();

	/**
	 * The dialogs that choose scene files (both or neither). Without them, the default, Open and Save As ask for a
	 * typed path. They are shown at the end of a frame, after it is drawn, since they block until the user is done.
	 */
	void SetFileDialogs(FEditorFileDialogs InDialogs) { FileDialogs = std::move(InDialogs); }

	/**
	 * Asks where to save the selected entity, with those below it, as a prefab: with the save dialog after this frame,
	 * or for a typed path. Does nothing without a selection or while playing.
	 */
	void RequestSavePrefab();

	/**
	 * Opens the prefab that the selected entity is an instance of, after asking about unsaved changes. GoBack comes
	 * back to this scene, which has the changed prefab then.
	 */
	void OpenPrefab();

	/** True while a prefab is open that was opened from a scene with a file. */
	bool CanGoBack() const { return !OpenedFrom.empty() && !IsPlaying(); }
	void GoBack();

	// ---- Files with an editor of their own ----

	/**
	 * Opens a file of the project, such as a material or a Blueprint, in the window that edits files of its kind. False
	 * if there is none for it (FContentBrowser::HasEditor).
	 */
	bool OpenAsset(const std::string& Path);

	/**
	 * Makes a new file, of the kind that its name says, and opens it. Parent is the one that it is a child of, or
	 * empty. False, logging why, if it cannot be written.
	 */
	bool CreateAsset(const std::string& Path, const std::string& Parent = {});

	FMaterialEditor& GetMaterialEditor() { return MaterialEditor; }
	FBlueprintEditor& GetBlueprintEditor() { return BlueprintEditor; }

	// ---- Game export ----

	/** True if games can be exported: the editor knows the Player app (FEditorDesc::PlayerExecutable). */
	bool CanExportGame() const { return !PlayerExecutable.empty(); }

	/**
	 * Exports the project's game into Folder (absolute, or relative to the project; see ExportGame in
	 * Core/GameExport.h) and logs the outcome. The files on disk are exported: a warning in the result (and the log)
	 * says when the open scene has unsaved changes, which the game does not get, and when the editor is a debug build,
	 * whose games are not for others.
	 */
	FGameExportResult ExportGame(const std::filesystem::path& Folder);

	/** File > Export Game...: asks for the folder (a dialog after this frame, or a typed path), then exports to it. */
	void RequestExportGame();

	/**
	 * Poses the scene's skeletons as their players say, while it is not playing. Frames do it by themselves; whoever
	 * else edits the scene and then asks where something is, or draws it, calls it in between.
	 */
	void UpdatePoses();

	/**
	 * Shows the scene's particle systems and materials as they are when they have played for Seconds, unless the game
	 * plays: for whoever draws the scene without frames before.
	 */
	void ShowEffectsAfter(float Seconds);

	FEditorSession& GetSession() { return *Session; }
	FEditorLog& GetLog() { return Log; }
	FRenderer& GetRenderer() { return *Renderer; }
	FAnimationLibrary& GetAnimations() { return Animations; }
	/**
	 * What finds ways through the scene the panels show, or null if the editor has nothing that does. It follows the
	 * scene only when asked to: call UpdateNow before asking it anything.
	 */
	INavigationSystem* GetNavigation() { return Navigation.get(); }
	/** What the particles of the edited scene collide with, as the scene is now; null if none of them do. */
	const IPhysicsWorld* UpdatePreviewPhysics();
	FRenderDevice& GetDevice() { return Device; }
	FAssetManager& GetAssets() { return Assets; }
	/** What reads scenes in the background for the game that plays; null while none does. */
	FLevelLoader* GetLevelLoader() { return Levels.get(); }
	const FTypeRegistry& GetTypes() const { return Types; }
	FEditorMaterials& GetMaterials() { return Materials; }
	FViewportPanel& GetViewport() { return Viewport; }
	FContentBrowser& GetContentBrowser() { return ContentBrowser; }
	FAnimationPanel& GetAnimationPanel() { return AnimationPanel; }
	FThumbnails& GetThumbnails() { return Thumbnails; }
	FPlaceActorsPanel& GetPlaceActors() { return PlaceActors; }
	/** What the mouse does to the ground while the Landscape panel has one of its tools chosen. */
	FLandscapeSculptor& GetLandscapeSculptor() { return LandscapeSculptor; }
	FUiContext& GetUi() { return *Ui; }

private:
	/** What a file is asked for. */
	enum class EFileRequest : uint8
	{
		None,
		OpenScene,
		SaveScene,
		SavePrefab,
	};

	/** What to do once the user has agreed to lose unsaved changes. */
	enum class EPendingAction : uint8
	{
		None,
		New,
		Open,
		/** SceneToOpen is a prefab, which the editor comes back from. */
		OpenPrefab,
		/** To where the prefab was opened from. */
		Back,
		Quit,
	};

	FEditor(FRenderDevice& InDevice, const FEditorDesc& Desc);

	void DrawMenuBar();
	/**
	 * Runs one frame of the play systems, after changing the scene if the game asked for another in the last one; when
	 * the game asks to quit (FEngineLoop::RequestQuit), play stops.
	 */
	void TickPlay(double DeltaSeconds);
	/** Adds the play systems for the session's scene, which the game knows by Path. */
	void StartPlayScene(std::string Path);
	/** Plays on in the scene at a path inside the project; if it cannot be loaded, the one that plays stays. */
	void ChangePlayScene(const FLevelChange& Change);
	/** The edited scene as a path inside the project, or empty if it has no file there. */
	std::string GetEditedScenePath() const;
	bool CanCompileCpp() const { return Gameplay.HasModule() && GameBuild.CanBuild(); }
	/** Logs what the running build wrote; loads the code once it has succeeded. */
	void UpdateCompile();
	void DrawNewClassPopup();
	void DrawToolbar();
	void DrawDockSpace();
	void DrawPopups();
	/** True while a gesture goes on whose edits are one undo step: a UI item in use, or a drag in the viewport. */
	bool IsGestureActive() const;
	/** Runs Action now, or after asking when the scene has unsaved changes. */
	void RunOrConfirm(EPendingAction Action);
	void RunAction(EPendingAction Action);
	/** What changes would be lost by Action: "the scene", and for Quit the files in the asset editors. */
	std::vector<std::string> GetUnsaved(EPendingAction Action) const;
	void Save();
	/** Saves to File, which becomes the scene's file, and logs the outcome. */
	void SaveAs(const std::filesystem::path& File);
	/** Saves the selection to File as a prefab (FEditorSession::SavePrefab), and logs the outcome. */
	void SavePrefab(const std::filesystem::path& File);
	/** Asks for the file: a dialog after this frame, or the typed path prompt. */
	void RequestFile(EFileRequest Request);
	/** Does what File was asked for. */
	void UseFile(EFileRequest Request, const std::filesystem::path& File);
	/** The file that is there when one is asked for; empty for a scene that has none. */
	std::filesystem::path GetSuggestedFile(EFileRequest Request) const;
	/** Shows the dialog RequestFile asked for, if any. */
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
	/** Before the assets, which load them. */
	FEditorMaterials Materials;
	FAssetManager Assets;
	std::unique_ptr<FRenderer> Renderer;
	FAnimationLibrary Animations;
	/** Of its own: a game that plays has another one. */
	std::unique_ptr<INavigationSystem> Navigation;
	/** FEditorDesc::PreviewPhysics, until it is made. */
	std::function<std::unique_ptr<IPhysicsWorld>(const FRenderer&)> MakePreviewPhysics;
	std::unique_ptr<IPhysicsWorld> PreviewPhysics;
	std::unique_ptr<FUiContext> Ui;
	FEditorGameplay Gameplay;
	FGameBuildSettings GameBuild;
	/** The project's C++ code, relative to the project, or empty. */
	std::filesystem::path GameModuleFile;
	std::unique_ptr<FEditorSession> Session;
	FViewportPanel Viewport;
	FAnimationPanel AnimationPanel;
	FContentBrowser ContentBrowser;
	FThumbnails Thumbnails;
	FPlaceActorsPanel PlaceActors;
	FLandscapePanel LandscapePanel;
	FLandscapeSculptor LandscapeSculptor;
	FProjectSettingsPanel ProjectSettings;
	FMaterialEditor MaterialEditor;
	FBlueprintEditor BlueprintEditor;
	/** All windows that edit a kind of files. */
	std::array<FAssetEditor*, 2> AssetEditors{&MaterialEditor, &BlueprintEditor};
	std::function<void(const FProject&)> ProjectChanged;
	FPlaySystemsFactory PlaySystems;
	std::function<void()> PlayStarting;
	/** While playing. */
	std::unique_ptr<FLevelLoader> Levels;
	/** The play systems, while playing. Declared after the session so it goes first. */
	std::unique_ptr<FEngineLoop> PlayLoop;
	bool bPaused = false;
	bool bStepRequested = false;
	/** While playing: the mouse is the game's if it wants it (WantsMouseCapture). */
	bool bMouseCaptured = false;
	/** While playing: the viewport is to look through the scene's camera once it has one. */
	bool bPossessPending = false;
	/** Whether the viewport looked through the scene's camera before playing, to go back to. */
	bool bSceneCameraBeforePlay = false;
	/** Whether the log said how to free the mouse in this play session. */
	bool bMouseCaptureAnnounced = false;
	IEditorScripting* Scripting = nullptr;
	FInputState GameInput;
	double SecondsSinceCodeWatch = 0.0;
	double SecondsSincePrefabWatch = 0.0;
	double SecondsSinceMaterialWatch = 0.0;
	/** What the materials in the viewport move with: while editing, and how long the game has played without pauses. */
	double EditSeconds = 0.0;
	double PlaySeconds = 0.0;
	FProcessDesc ScriptBuildCommand;
	std::unique_ptr<FCodeBuild> CodeBuild;
	std::optional<bool> bLastCompileSucceeded;

	EPendingAction PendingAction = EPendingAction::None;
	/** Popups to open this frame (ImGui opens popups from the same ID stack that draws them). */
	bool bOpenConfirm = false;
	bool bOpenPathPrompt = false;
	FEditorFileDialogs FileDialogs;
	/** A dialog to show after the frame. */
	EFileRequest PendingDialog = EFileRequest::None;
	/** What the path prompt asks for. */
	EFileRequest PromptRequest = EFileRequest::OpenScene;
	std::string PromptPath;
	std::filesystem::path SceneToOpen;
	/** A scene that a prefab was opened from, or a prefab that another was, and how it was looked at. */
	struct FOpenedFrom
	{
		std::filesystem::path File;
		FEditorCamera Camera;
	};
	std::vector<FOpenedFrom> OpenedFrom;
	std::filesystem::path PlayerExecutable;
	std::filesystem::path DotNetRoot;
	/** The folder dialog for an export is shown after this frame. */
	bool bPendingExportDialog = false;
	bool bOpenExportPrompt = false;
	/** The typed export folder; it starts as the last folder exported to. */
	std::string ExportPath = "Export";
	/** The New C++ Class popup: whether to open it, what is typed and chosen, and why the last try failed. */
	bool bOpenNewClass = false;
	std::string NewClassName;
	std::string NewClassParent = "Actor";
	std::string NewClassError;
	/** The name field gets the keyboard: when the window opens, and after a name was refused. */
	bool bFocusNewClassName = false;
	bool bWantsToQuit = false;
};
