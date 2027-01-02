#include "Editor/Editor.h"

#include "Core/AnimationAssets.h"
#include "Core/BuildConfiguration.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Core/Particles.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectIcon.h"
#include "Core/ProjectScene.h"
#include "Core/ProjectTemplate.h"
#include "Core/Trails.h"
#include "Core/WidgetLayout.h"
#include "Editor/EditorStyle.h"
#include "Editor/ParticlePreview.h"
#include "Editor/SelectionTools.h"
#include "Gameplay/GameModule.h"
#include "Graphics/ClearTexture.h"
#include "Graphics/RendererAssets.h"
#include "Platform/ExecutableIcon.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
constexpr const char* ConfirmPopupName = "Unsaved Changes";
constexpr const char* ScenePopupName = "Scene File";
constexpr const char* PrefabPopupName = "Prefab File";
constexpr const char* ExportPopupName = "Export Game";
constexpr const char* NewClassPopupName = "New C++ Class";

enum class EToolbarIcon : uint8
{
	Play,
	Pause,
	Step,
	Stop,
};

/** A square button with an icon drawn on it, and a tooltip. Id names it, without showing. */
bool ToolbarIconButton(const char* Id, EToolbarIcon Icon, const char* Tooltip, bool bEnabled = true)
{
	const float Size = ImGui::GetFrameHeight();
	ImGui::BeginDisabled(!bEnabled);
	const bool bClicked = ImGui::Button(Id, ImVec2(Size, Size));
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", Tooltip);
	}

	const ImVec2 Min = ImGui::GetItemRectMin();
	const ImVec2 Max = ImGui::GetItemRectMax();
	const ImVec2 Center((Min.x + Max.x) * 0.5f, (Min.y + Max.y) * 0.5f);
	const float Radius = Size * 0.27f;
	ImU32 Color = ImGui::GetColorU32(bEnabled ? ImGuiCol_Text : ImGuiCol_TextDisabled);
	if (bEnabled && Icon == EToolbarIcon::Play)
	{
		Color = IM_COL32(90, 200, 90, 255);
	}
	else if (bEnabled && Icon == EToolbarIcon::Stop)
	{
		Color = IM_COL32(220, 75, 65, 255);
	}
	ImDrawList* DrawList = ImGui::GetWindowDrawList();
	const auto At = [&Center](float X, float Y) { return ImVec2(Center.x + X, Center.y + Y); };
	switch (Icon)
	{
		case EToolbarIcon::Play:
			DrawList->AddTriangleFilled(
				At(-Radius * 0.7f, -Radius), At(-Radius * 0.7f, Radius), At(Radius, 0.0f), Color);
			break;
		case EToolbarIcon::Pause:
			DrawList->AddRectFilled(At(-Radius * 0.8f, -Radius), At(-Radius * 0.2f, Radius), Color);
			DrawList->AddRectFilled(At(Radius * 0.2f, -Radius), At(Radius * 0.8f, Radius), Color);
			break;
		case EToolbarIcon::Step:
			DrawList->AddTriangleFilled(At(-Radius, -Radius), At(-Radius, Radius), At(Radius * 0.5f, 0.0f), Color);
			DrawList->AddRectFilled(At(Radius * 0.55f, -Radius), At(Radius, Radius), Color);
			break;
		case EToolbarIcon::Stop:
			DrawList->AddRectFilled(At(-Radius * 0.85f, -Radius * 0.85f), At(Radius * 0.85f, Radius * 0.85f), Color);
			break;
	}
	return bClicked;
}

/** Puts the project's icon, if it has one, on its exported game; the problem if that cannot be done. */
std::string GiveGameIcon(const std::filesystem::path& ProjectRoot, const std::filesystem::path& Executable)
{
	const FProjectLoadResult Project = LoadProjectFile(ProjectRoot / FProject::FileName);
	std::string Problem;
	const std::optional<FImageData> Icon = LoadProjectIcon(ProjectRoot, Project.Project, Problem);
	if (Icon)
	{
		SetExecutableIcon(Executable, MakeIconImages(*Icon), Problem);
	}
	return Problem;
}
} // namespace

FEditor::FEditor(FRenderDevice& InDevice, const FEditorDesc& Desc)
	: Device(InDevice), Materials(Desc.ProjectRoot, Desc.GameBuild.ShaderCompiler), Assets(Desc.ProjectRoot),
	  MakePreviewPhysics(Desc.PreviewPhysics), GameBuild(Desc.GameBuild), Viewport(Desc.TargetFormat),
	  ContentBrowser(Desc.ProjectRoot),
	  Thumbnails(InDevice, Types, Desc.ProjectRoot, Desc.TargetFormat, Materials.GetSource()),
	  ProjectSettings(Desc.ProjectRoot),
	  MaterialEditor(InDevice, Materials, Thumbnails, Desc.ProjectRoot, Desc.TargetFormat),
	  BlueprintEditor(Gameplay, Types, Assets, ProjectSettings.GetSettings()), ProjectChanged(Desc.ProjectChanged),
	  PlaySystems(Desc.PlaySystems), PlayStarting(Desc.PlayStarting), PlayerExecutable(Desc.PlayerExecutable),
	  DotNetRoot(Desc.DotNetRoot)
{
}

std::unique_ptr<FEditor> FEditor::Create(FRenderDevice& Device, FWindow* Window, const FEditorDesc& Desc)
{
	std::unique_ptr<FEditor> Editor(new FEditor(Device, Desc));
	FEditorLog& Log = Editor->Log;
	FLog::SetSink(
		[&Log](ELogVerbosity Verbosity, const char* Category, const std::string& Message)
		{
			if (FThumbnails::IsWorking())
			{
				return;
			}
			Log.Add(Verbosity, Category, Message);
			// Problems also go to the terminal, where they are still readable if the editor goes down.
			if (Verbosity <= ELogVerbosity::Warning)
			{
				std::fprintf(stderr, "[%s] %s: %s\n", LexToString(Verbosity), Category, Message.c_str());
			}
		});

	RegisterEngineTypes(Editor->Types);
	Editor->Renderer = FRenderer::Create(Device);
	if (!Editor->Renderer)
	{
		return nullptr;
	}
	RegisterRendererAssets(Editor->Assets, *Editor->Renderer, Editor->Materials.GetSource());
	RegisterAnimationAssets(Editor->Assets, Editor->Animations);
	if (Desc.Navigation)
	{
		Editor->Navigation = Desc.Navigation(*Editor->Renderer);
	}

	FUiContextDesc UiDesc;
	UiDesc.bDocking = true;
	UiDesc.IniPath = Desc.IniPath;
	Editor->Ui = FUiContext::Create(Device, Window, UiDesc);
	if (!Editor->Ui)
	{
		return nullptr;
	}
	ApplyEditorStyle(ImGui::GetStyle());
	AddEditorFont(*ImGui::GetIO().Fonts);
	Editor->Session = std::make_unique<FEditorSession>(Editor->Types, &Editor->Assets);
	Editor->Session->SetLandscapes(Editor->Renderer->GetLandscapes());
	return Editor;
}

FEditor::~FEditor()
{
	// The play systems may hold on to the scene and log while letting go.
	Stop();
	FLog::SetSink(nullptr);
}

void FEditor::UpdatePoses()
{
	// The play systems have their own (FAnimationSystem).
	if (!IsPlaying())
	{
		AnimationPanel.UpdatePoses(Session->GetScene(), Animations);
	}
}

void FEditor::ShowEffectsAfter(float Seconds)
{
	if (!IsPlaying())
	{
		Renderer->SetTime(Seconds);
		FScene& Scene = Session->GetScene();
		ResetParticles(Scene);
		ResetTrails(Scene);
		UpdateParticles(Scene, Seconds, UpdatePreviewPhysics());
		UpdateTrails(Scene, Seconds);
	}
}

const IPhysicsWorld* FEditor::UpdatePreviewPhysics()
{
	if (!HasCollidingParticles(Session->GetScene()))
	{
		return nullptr;
	}
	if (MakePreviewPhysics)
	{
		PreviewPhysics = MakePreviewPhysics(*Renderer);
		MakePreviewPhysics = nullptr;
	}
	// A stroke of the landscape brush changes the ground in each frame, and making its shape again takes time.
	if (PreviewPhysics && !Viewport.IsSculpting())
	{
		PreviewPhysics->Follow(Session->GetScene());
	}
	return PreviewPhysics.get();
}

void FEditor::Frame(double DeltaSeconds, nvrhi::ITexture* Target)
{
	UpdateCompile();

	// Code that was compiled outside the editor is picked up by itself. The editor's own build loads it when it is
	// done.
	SecondsSinceCodeWatch += DeltaSeconds;
	if (SecondsSinceCodeWatch >= CodeWatchSeconds && !IsCompiling())
	{
		SecondsSinceCodeWatch = 0.0;
		FScene* const PlayScene = IsPlaying() ? &Session->GetScene() : nullptr;
		if (Gameplay.HaveScriptsChanged())
		{
			PP_LOG(Editor, Log, "The C++ code changed on disk: loading it again");
			Gameplay.ReloadScripts(PlayScene);
		}
		if (Gameplay.RefreshBlueprints(IsPlaying(), false) && !IsPlaying())
		{
			PP_LOG(Editor, Log, "Blueprints changed on disk: loaded them again");
		}
		if (Scripting != nullptr && Scripting->HaveScriptsChanged())
		{
			PP_LOG(Editor, Log, "The script assemblies changed on disk: reloading them");
			Scripting->ReloadScripts(PlayScene);
		}
	}

	// Prefabs may be changed by other programs too. Not while a drag holds on to an entity, which would be another
	// then.
	SecondsSincePrefabWatch += DeltaSeconds;
	if (SecondsSincePrefabWatch >= PrefabWatchSeconds && !IsPlaying() && !Session->HasUncommittedChanges() &&
		!IsGestureActive() && !ImGui::IsAnyMouseDown())
	{
		SecondsSincePrefabWatch = 0.0;
		if (Session->RefreshPrefabs())
		{
			PP_LOG(Editor, Log, "Prefabs changed on disk: their instances follow");
		}
	}

	SecondsSinceMaterialWatch += DeltaSeconds;
	if (SecondsSinceMaterialWatch >= MaterialWatchSeconds)
	{
		SecondsSinceMaterialWatch = 0.0;
		Materials.Refresh(Assets, *Renderer);
	}
	if (!IsPlaying())
	{
		EditSeconds += DeltaSeconds;
		Renderer->SetTime(EditSeconds);
	}

	// The systems run before the panels are built, so they show this frame's state.
	if (PlayLoop != nullptr && (!bPaused || bStepRequested))
	{
		TickPlay(bStepRequested ? PlayFixedDeltaSeconds : DeltaSeconds);
		bStepRequested = false;
	}
	if (bPossessPending && IsPlaying() &&
		(!Session->GetScene().FindViewCamera().IsNull() || HasScreenWidgets(Session->GetScene())))
	{
		// The game has a camera to look through now (a game mode's pawn makes one in the first frame), or is a menu
		// that needs none.
		bPossessPending = false;
		Viewport.SetUseSceneCamera(true);
	}
	if (WantsMouseCapture() && !bMouseCaptureAnnounced)
	{
		bMouseCaptureAnnounced = true;
		PP_LOG(Editor, Log, "The game has the mouse: Shift+F1 frees it, and a click in the viewport gives it back");
	}

	// While the game has the mouse, the editor's UI does not see it.
	ImGuiIO& Io = ImGui::GetIO();
	if (WantsMouseCapture())
	{
		Io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
	}
	else
	{
		Io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
	}
	const nvrhi::TextureDesc& TargetDesc = Target->getDesc();
	Ui->BeginFrame(DeltaSeconds,
				   glm::ivec2(static_cast<int32>(TargetDesc.width), static_cast<int32>(TargetDesc.height)));
	if (Io.AppFocusLost)
	{
		bMouseCaptured = false;
	}

	DrawMenuBar();
	DrawToolbar();
	DrawDockSpace();
	const EPrefabRequest FromOutliner = DrawOutlinerPanel(*Session, &Assets, Renderer.get());
	const EPrefabRequest FromDetails = DrawDetailsPanel(*Session, &Assets, Scripting, &Gameplay);
	for (const EPrefabRequest Request : {FromOutliner, FromDetails})
	{
		switch (Request)
		{
			case EPrefabRequest::None:
				break;
			case EPrefabRequest::SaveAs:
				RequestSavePrefab();
				break;
			case EPrefabRequest::Open:
				OpenPrefab();
				break;
		}
	}
	if (const std::optional<FJson> Clicked = PlaceActors.Draw(Gameplay.GetClasses()))
	{
		// Where the middle of the viewport looks.
		const FPlacement Place = Viewport.GetPlacement(Session->GetScene(), *Renderer, Viewport.GetImageSize() * 0.5f);
		Viewport.Place(*Session, *Renderer, *Clicked, Place, "the actor");
	}
	// After the one that shares its place, so that that one is in front at first.
	LandscapePanel.Draw(*Session, Assets, LandscapeSculptor);
	if (ProjectSettings.Draw(Gameplay.GetClasses(), DeltaSeconds) && ProjectChanged)
	{
		ProjectChanged(ProjectSettings.GetSettings().Get());
	}
	AnimationPanel.Draw(*Session, Assets, Animations, IsPlaying(), DeltaSeconds);
	// After the panels, so that what they changed shows at once.
	UpdatePoses();
	if (!IsPlaying())
	{
		PreviewParticles(
			Session->GetScene(), Session->GetSelection(), static_cast<float>(DeltaSeconds), UpdatePreviewPhysics());
	}
	Viewport.SetGameHasKeys(WantsGameInput());
	// A prefab mostly has no light in it.
	Viewport.SetWorkLight(!IsPlaying() && IsPrefabFileName(PathToUtf8(Session->GetScenePath().filename())));
	Viewport.Draw(*Session, *Renderer, Device, &Assets, Navigation.get(), &LandscapeSculptor);
	if (IsPlaying() && Viewport.IsUsingSceneCamera() && Viewport.WasSceneClicked())
	{
		bMouseCaptured = true;
	}
	// The log before the browser: of the windows sharing a dock node, the one created last comes to the front.
	DrawOutputLogPanel(Log);
	// Neither a game nor a drag is to be held up by them.
	Thumbnails.Update(!IsPlaying() && !IsGestureActive() && !ImGui::IsAnyMouseDown());
	if (const std::optional<FContentRequest> Request = ContentBrowser.Draw(&Thumbnails))
	{
		switch (Request->Kind)
		{
			case EContentRequest::OpenScene:
				SceneToOpen = Assets.GetProjectRoot() / PathFromUtf8(Request->Path);
				RunOrConfirm(EPendingAction::Open);
				break;
			case EContentRequest::OpenAsset:
				OpenAsset(Request->Path);
				break;
			case EContentRequest::Create:
				CreateAsset(Request->Path, Request->Parent);
				break;
		}
	}
	if (MaterialEditor.Draw(DeltaSeconds))
	{
		Materials.Refresh(Assets, *Renderer, MaterialEditor.GetReference());
	}
	if (BlueprintEditor.Draw(DeltaSeconds))
	{
		Gameplay.ReloadBlueprints(IsPlaying());
	}

	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RunOrConfirm(EPendingAction::New);
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RequestFile(EFileRequest::OpenScene);
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal))
	{
		Save();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RequestFile(EFileRequest::SaveScene);
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_R, ImGuiInputFlags_RouteGlobal) && HasCode())
	{
		ReloadCode();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_B, ImGuiInputFlags_RouteGlobal) && CanCompile() && !IsCompiling())
	{
		Compile();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_P, ImGuiInputFlags_RouteGlobal))
	{
		if (IsPlaying())
		{
			Stop();
		}
		else
		{
			Play();
		}
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P, ImGuiInputFlags_RouteGlobal) && IsPlaying())
	{
		SetPaused(!bPaused);
	}
	if (ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_F1, ImGuiInputFlags_RouteGlobal))
	{
		bMouseCaptured = false;
	}
	// Text fields take Ctrl+Z for themselves (their routes win over global ones). A gesture in progress keeps its
	// changes until it ends.
	const bool bGesture = IsGestureActive();
	constexpr ImGuiInputFlags HistoryFlags = ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_Repeat;
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, HistoryFlags) && !bGesture)
	{
		Session->Undo();
	}
	if ((ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, HistoryFlags) ||
		 ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, HistoryFlags)) &&
		!bGesture)
	{
		Session->Redo();
	}
	// The keys that edit the selection belong to a text field while one is being typed in, and to a game that has them.
	const bool bEditKeys = !ImGui::GetIO().WantTextInput && !bGesture && !WantsGameInput();
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		CopySelection();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_X, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		CutSelection();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		PasteClipboard();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		Session->DuplicateEntities(Session->GetSelectedEntities());
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_A, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		Session->SelectAll();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_G, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		GroupSelection(*Session, Renderer.get());
	}
	if (ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_G, ImGuiInputFlags_RouteGlobal) && bEditKeys)
	{
		Session->UngroupEntities(Session->GetSelectedEntities());
	}
	DrawPopups();
	// Once no gesture holds them, the frame's edits (a gizmo drag, a dragged number, a typed name) become one undo
	// step.
	if (Session->HasUncommittedChanges() && !IsGestureActive())
	{
		Session->Commit();
	}

	nvrhi::IDevice* NvDevice = Device.GetDevice();
	nvrhi::CommandListHandle CommandList = NvDevice->createCommandList();
	CommandList->open();
	ClearColorTexture(*CommandList, Target, nvrhi::Color(0.08f, 0.08f, 0.09f, 1.0f));
	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	Ui->Render(Target);
	RunFileDialog();
}

void FEditor::RequestQuit()
{
	RunOrConfirm(EPendingAction::Quit);
}

void FEditor::SetGameModule(const std::string& Name)
{
	PP_CHECKF(!IsPlaying(), "The C++ code cannot change while the game plays");
	GameModuleFile = GetGameModulePath(Name);
	Gameplay.SetModule(Name.empty() ? std::filesystem::path() : Assets.GetProjectRoot() / GameModuleFile);
	Gameplay.SetBlueprints(Assets.GetProjectRoot(), Types, Assets);
	Viewport.SetClasses(&Gameplay.GetClasses());
}

FClassTemplateResult FEditor::CreateClass(std::string_view Name, std::string_view Parent)
{
	FClassTemplateResult Result;
	const std::filesystem::path& Root = Assets.GetProjectRoot();
	// Before the project is prepared for a class it does not get.
	Result.Error = CheckNewGameplayClass(Root / GameSourceFolder, Name, Parent, Gameplay.GetClasses());
	if (!Result.Error.empty())
	{
		PP_LOG(Editor, Error, "Cannot create the class: %s", Result.Error.c_str());
		return Result;
	}
	if (!Gameplay.HasModule())
	{
		std::string Module;
		if (IsPlaying())
		{
			Result.Error = "Stop playing first: this is the project's first C++ class";
		}
		else
		{
			Result.Error = AddGameModuleToProject(Root, Module);
		}
		if (!Result.Error.empty())
		{
			PP_LOG(Editor, Error, "Cannot prepare the project for C++ code: %s", Result.Error.c_str());
			return Result;
		}
		PP_LOG(Editor, Log, "Prepared the project for C++ code: CMakeLists.txt builds it");
		SetGameModule(Module);
	}
	Result = CreateGameplayClass(Root / GameSourceFolder, Name, Parent, Gameplay.GetClasses());
	if (!Result.bSuccess)
	{
		PP_LOG(Editor, Error, "Cannot create the class: %s", Result.Error.c_str());
		return Result;
	}
	PP_LOG(Editor,
		   Log,
		   "Created %s: edit %s and %s",
		   Result.CppName.c_str(),
		   PathToUtf8(Result.Header).c_str(),
		   PathToUtf8(Result.Source).c_str());
	ContentBrowser.Refresh();
	return Result;
}

bool FEditor::ReloadCode()
{
	Gameplay.RefreshBlueprints(IsPlaying(), true);
	if (!HasCode())
	{
		return false;
	}
	FScene* const PlayScene = IsPlaying() ? &Session->GetScene() : nullptr;
	const bool bGameplayLoaded = Gameplay.ReloadScripts(PlayScene);
	if (Scripting == nullptr)
	{
		return bGameplayLoaded;
	}
	const bool bScriptsLoaded = Scripting->ReloadScripts(PlayScene);
	if (bScriptsLoaded)
	{
		PP_LOG(Editor, Log, "Reloaded the scripts");
	}
	return bGameplayLoaded && bScriptsLoaded;
}

bool FEditor::Compile()
{
	if (!CanCompile() || IsCompiling())
	{
		return false;
	}
	std::vector<FProcessDesc> Commands;
	if (CanCompileCpp())
	{
		Commands = MakeGameBuildCommands(GameBuild, Assets.GetProjectRoot());
	}
	if (!ScriptBuildCommand.Program.empty())
	{
		Commands.push_back(ScriptBuildCommand);
	}
	CodeBuild = FCodeBuild::Start(std::move(Commands));
	if (!CodeBuild)
	{
		return false;
	}
	PP_LOG(Editor, Log, "Compiling the game's code");
	return true;
}

void FEditor::CancelCompile()
{
	if (CodeBuild)
	{
		CodeBuild->Cancel();
		CodeBuild->Poll();
		CodeBuild.reset();
		bLastCompileSucceeded = false;
		PP_LOG(Editor, Warning, "Cancelled compiling");
	}
}

void FEditor::UpdateCompile()
{
	if (!CodeBuild)
	{
		return;
	}
	const std::optional<int32> ExitCode = CodeBuild->Poll();
	if (!ExitCode)
	{
		return;
	}
	CodeBuild.reset();
	bLastCompileSucceeded = *ExitCode == 0;
	if (*ExitCode != 0)
	{
		PP_LOG(Editor, Error, "Compiling failed (exit code %d): the code stays as it was", *ExitCode);
		return;
	}
	PP_LOG(Editor, Log, "Compiling succeeded");
	ReloadCode();
}

bool FEditor::Play()
{
	if (IsPlaying() || !Session->BeginPlay())
	{
		return false;
	}
	Gameplay.RefreshBlueprints(false, true);
	if (Scripting != nullptr)
	{
		Scripting->OnPlayStarting();
	}
	if (PlayStarting)
	{
		PlayStarting();
	}
	Levels = std::make_unique<FLevelLoader>(Types, Assets);
	PlayLoop = std::make_unique<FEngineLoop>(PlayFixedDeltaSeconds);
	PlaySeconds = 0.0;
	StartPlayScene(GetEditedScenePath());
	bPaused = false;
	bStepRequested = false;
	// As Unreal's Play In Editor: the viewport gets the keyboard and the mouse, and looks through the game's camera.
	bMouseCaptured = true;
	bMouseCaptureAnnounced = false;
	bPossessPending = true;
	bSceneCameraBeforePlay = Viewport.IsUsingSceneCamera();
	Viewport.RequestFocus();
	PP_LOG(Editor, Log, "Playing");
	return true;
}

bool FEditor::Stop()
{
	if (!IsPlaying())
	{
		return false;
	}
	PlayLoop.reset();
	Levels.reset();
	Session->EndPlay();
	bPaused = false;
	bStepRequested = false;
	bMouseCaptured = false;
	bPossessPending = false;
	Viewport.SetUseSceneCamera(bSceneCameraBeforePlay);
	PP_LOG(Editor, Log, "Stopped playing; the scene is back as it was");
	Gameplay.OnPlayStopped();
	return true;
}

void FEditor::SetPaused(bool bInPaused)
{
	bPaused = IsPlaying() && bInPaused;
	if (bPaused)
	{
		bMouseCaptured = false;
	}
}

bool FEditor::WantsGameInput() const
{
	return IsPlaying() && Viewport.IsFocused() && !Viewport.IsFlying() &&
		   (WantsMouseCapture() || !PlayLoop->WantsMouseCapture());
}

void FEditor::UpdateGameInput(const FInputState& WindowInput)
{
	const bool bPass = WantsGameInput();
	GameInput.Follow(WindowInput, bPass);
	if (bPass)
	{
		GameInput.CropScreen(glm::dvec2(Viewport.GetImageOrigin()), glm::dvec2(Viewport.GetImageSize()));
	}
}

bool FEditor::WantsMouseCapture() const
{
	return IsPlaying() && !bPaused && bMouseCaptured && Viewport.IsUsingSceneCamera() && PlayLoop->WantsMouseCapture();
}

bool FEditor::WaitForCompile()
{
	while (CodeBuild)
	{
		UpdateCompile();
		if (CodeBuild)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
	}
	return bLastCompileSucceeded.value_or(false);
}

bool FEditor::RunPlayFrames(uint32 NumFrames, double DeltaSeconds)
{
	if (!PlayLoop)
	{
		return false;
	}
	for (uint32 Frame = 0; Frame < NumFrames && PlayLoop != nullptr; ++Frame)
	{
		// These frames take no time, so there is none for reading files: what they show must not depend on that.
		Levels->Finish();
		TickPlay(DeltaSeconds);
		GameInput.BeginFrame();
	}
	return true;
}

std::string FEditor::GetEditedScenePath() const
{
	const std::filesystem::path& File = Session->GetScenePath();
	if (File.empty())
	{
		return {};
	}
	const std::filesystem::path Relative =
		File.lexically_normal().lexically_relative(Assets.GetProjectRoot().lexically_normal());
	return FAssetManager::NormalizeReference(PathToUtf8(Relative)).value_or(std::string());
}

void FEditor::StartPlayScene(std::string Path)
{
	PlayLoop->SetScenePath(std::move(Path));
	if (PlaySystems)
	{
		PlaySystems(Session->GetScene(), *PlayLoop);
	}
}

void FEditor::ChangePlayScene(const FLevelChange& Change)
{
	const std::string& Path = Change.Path;
	if (Path == GetEditedScenePath())
	{
		// Not from its file, which lacks what is not saved yet.
		PlayLoop->EndScene();
		Session->RestartPlayScene();
	}
	else
	{
		auto Next = std::make_unique<FScene>();
		Next->GetRegistry().InvalidateHandlesOf(Session->GetScene().GetRegistry());
		if (!LoadProjectScene(*Next, Change, Types, Assets, "Editor"))
		{
			return;
		}
		PlayLoop->EndScene();
		Session->ReplacePlayScene(std::move(Next));
	}
	PP_LOG(Editor, Log, "The game opened %s", Path.empty() ? "its scene anew" : Path.c_str());
	StartPlayScene(Path);
}

void FEditor::TickPlay(double DeltaSeconds)
{
	if (const std::optional<FLevelChange> Change = Levels->Update(*PlayLoop))
	{
		ChangePlayScene(*Change);
	}
	PlaySeconds += PlayLoop->IsPaused() ? 0.0 : DeltaSeconds;
	Renderer->SetTime(PlaySeconds);
	PlayLoop->Tick(Session->GetScene(), DeltaSeconds);
	if (PlayLoop->IsQuitRequested())
	{
		PP_LOG(Editor, Log, "The game quit, so play stopped");
		Stop();
	}
}

void FEditor::StepFrame()
{
	bStepRequested = IsPlaying() && bPaused;
}

bool FEditor::OpenScene(const std::filesystem::path& Path)
{
	const std::filesystem::path File = Path.is_absolute() ? Path : Assets.GetProjectRoot() / Path;
	// All that it needs is read on several threads at once; then opening it finds its assets there.
	std::error_code FileError;
	const std::optional<std::string> Reference = Assets.GetPrefabs()->GetReference(File);
	if (Reference && std::filesystem::is_regular_file(File, FileError))
	{
		FLevelLoader Loader(Types, Assets);
		Loader.Preload(*Reference, "Editor");
		Loader.Finish();
	}
	std::string Error;
	std::vector<std::string> Warnings;
	const bool bOpened = Session->OpenScene(File, Error, Warnings);
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", PathToUtf8(File).c_str(), Warning.c_str());
	}
	if (!bOpened)
	{
		PP_LOG(Editor, Error, "Cannot open %s: %s", PathToUtf8(File).c_str(), Error.c_str());
		return false;
	}
	PP_LOG(Editor, Log, "Opened %s", PathToUtf8(File).c_str());
	OpenedFrom.clear();
	return true;
}

void FEditor::DrawMenuBar()
{
	// A tinted bar says the scene on screen is being played, and that changes to it will not last.
	if (IsPlaying())
	{
		ImGui::PushStyleColor(ImGuiCol_MenuBarBg, ImVec4(0.12f, 0.24f, 0.40f, 1.0f));
	}
	const bool bBarOpen = ImGui::BeginMainMenuBar();
	if (IsPlaying())
	{
		ImGui::PopStyleColor();
	}
	if (!bBarOpen)
	{
		return;
	}
	const bool bEditing = !IsPlaying();
	if (ImGui::BeginMenu("File"))
	{
		if (ImGui::MenuItem("New Scene", "Ctrl+N", false, bEditing))
		{
			RunOrConfirm(EPendingAction::New);
		}
		if (ImGui::MenuItem("Open Scene...", "Ctrl+O", false, bEditing))
		{
			RequestFile(EFileRequest::OpenScene);
		}
		if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, bEditing))
		{
			Save();
		}
		if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S", false, bEditing))
		{
			RequestFile(EFileRequest::SaveScene);
		}
		if (ImGui::MenuItem(
				"Save Selected as Prefab...", nullptr, false, bEditing && Session->GetSelectedEntities().size() == 1))
		{
			RequestSavePrefab();
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Export Game...", nullptr, false, CanExportGame()))
		{
			RequestExportGame();
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Quit"))
		{
			RequestQuit();
		}
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("Edit"))
	{
		// "###" keeps each item's id the same while its label names the step.
		const std::string UndoLabel = "Undo " + Session->GetUndoDescription() + "###Undo";
		if (ImGui::MenuItem(UndoLabel.c_str(), "Ctrl+Z", false, Session->CanUndo()))
		{
			Session->Undo();
		}
		const std::string RedoLabel = "Redo " + Session->GetRedoDescription() + "###Redo";
		if (ImGui::MenuItem(RedoLabel.c_str(), "Ctrl+Y", false, Session->CanRedo()))
		{
			Session->Redo();
		}
		ImGui::Separator();
		const bool bSelected = !Session->GetSelection().IsNull();
		if (ImGui::MenuItem("Cut", "Ctrl+X", false, bSelected))
		{
			CutSelection();
		}
		if (ImGui::MenuItem("Copy", "Ctrl+C", false, bSelected))
		{
			CopySelection();
		}
		const char* Clipboard = ImGui::GetClipboardText();
		if (ImGui::MenuItem("Paste", "Ctrl+V", false, Clipboard != nullptr && Clipboard[0] != '\0'))
		{
			PasteClipboard();
		}
		if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, bSelected))
		{
			Session->DuplicateEntities(Session->GetSelectedEntities());
		}
		if (ImGui::MenuItem("Delete", "Del", false, bSelected))
		{
			Session->DestroyEntities(Session->GetSelectedEntities());
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Select All", "Ctrl+A"))
		{
			Session->SelectAll();
		}
		if (ImGui::MenuItem("Group", "Ctrl+G", false, bSelected))
		{
			GroupSelection(*Session, Renderer.get());
		}
		if (ImGui::MenuItem("Ungroup", "Shift+G", false, bSelected))
		{
			Session->UngroupEntities(Session->GetSelectedEntities());
		}
		if (ImGui::MenuItem("Snap to Floor", "End", false, bSelected))
		{
			SnapSelectionToFloor(*Session, *Renderer);
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Project Settings..."))
		{
			ProjectSettings.Open();
		}
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("Tools"))
	{
		if (ImGui::MenuItem("New C++ Class...", nullptr, false, bEditing && GameBuild.CanBuild()))
		{
			RequestNewClass();
		}
		ImGui::Separator();
		if (IsCompiling())
		{
			if (ImGui::MenuItem("Cancel Compiling"))
			{
				CancelCompile();
			}
		}
		else if (ImGui::MenuItem("Compile", "Ctrl+B", false, CanCompile()))
		{
			Compile();
		}
		if (ImGui::MenuItem("Reload Code", "Ctrl+R", false, HasCode()))
		{
			ReloadCode();
		}
		ImGui::EndMenu();
	}
	// The scene's file and whether it has unsaved changes, at the right end of the bar.
	const std::filesystem::path& ScenePath = Session->GetScenePath();
	std::string Title = ScenePath.empty() ? std::string("Untitled") : PathToUtf8(ScenePath.filename());
	if (Session->IsModified())
	{
		Title += " *";
	}
	const float Width = ImGui::CalcTextSize(Title.c_str()).x + ImGui::GetStyle().ItemSpacing.x * 2.0f;
	ImGui::SameLine(ImGui::GetWindowWidth() - Width);
	ImGui::TextUnformatted(Title.c_str());
	ImGui::EndMainMenuBar();
}

void FEditor::DrawToolbar()
{
	// Below the menus, as Unreal's main toolbar: the scene's file on the left, the code and the game in the middle.
	const ImGuiStyle& Style = ImGui::GetStyle();
	constexpr float Padding = 4.0f;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Style.WindowPadding.x, Padding));
	const bool bOpen = ImGui::BeginViewportSideBar(MainToolbarName,
												   ImGui::GetMainViewport(),
												   ImGuiDir_Up,
												   ImGui::GetFrameHeight() + Padding * 2.0f,
												   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
													   ImGuiWindowFlags_NoSavedSettings);
	ImGui::PopStyleVar();
	if (!bOpen)
	{
		ImGui::End();
		return;
	}
	ImGui::BeginDisabled(IsPlaying());
	if (ImGui::Button("Save"))
	{
		Save();
	}
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Save the scene (Ctrl+S)");
	}
	if (CanGoBack())
	{
		ImGui::SameLine();
		const std::string Label = "Back to " + PathToUtf8(OpenedFrom.back().File.filename()) + ToolbarBackId;
		if (ImGui::Button(Label.c_str()))
		{
			GoBack();
		}
		ImGui::SetItemTooltip("Close this prefab and go on with the scene that it was opened from");
	}

	// "###" keeps the button's id while its label changes.
	const char* CompileLabel = IsCompiling() ? "Compiling...###Compile" : "Compile###Compile";
	const float IconWidth = ImGui::GetFrameHeight() + Style.ItemSpacing.x;
	const float Width = ImGui::CalcTextSize(CompileLabel, nullptr, true).x + Style.FramePadding.x * 2.0f +
						Style.ItemSpacing.x + IconWidth * (IsPlaying() ? 3.0f : 1.0f);
	ImGui::SameLine();
	ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), (ImGui::GetWindowWidth() - Width) * 0.5f));
	ImGui::BeginDisabled(!CanCompile() || IsCompiling());
	if (ImGui::Button(CompileLabel))
	{
		Compile();
	}
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s",
						  CanCompile() ? "Compile the game's code and load it (Ctrl+B)"
									   : "The project has no code to compile yet: Tools > New C++ Class...");
	}
	ImGui::SameLine();
	if (!IsPlaying())
	{
		if (ToolbarIconButton(ToolbarPlayId,
							  EToolbarIcon::Play,
							  "Play the scene in the viewport (Ctrl+P); Stop brings it back as it is now"))
		{
			Play();
		}
		ImGui::End();
		return;
	}
	if (bPaused ? ToolbarIconButton(ToolbarResumeId, EToolbarIcon::Play, "Resume (Ctrl+Shift+P)")
				: ToolbarIconButton(ToolbarPauseId, EToolbarIcon::Pause, "Pause (Ctrl+Shift+P)"))
	{
		SetPaused(!bPaused);
	}
	ImGui::SameLine();
	if (ToolbarIconButton(ToolbarStepId, EToolbarIcon::Step, "Advance the paused game by one frame", bPaused))
	{
		StepFrame();
	}
	ImGui::SameLine();
	if (ToolbarIconButton(ToolbarStopId, EToolbarIcon::Stop, "Stop playing (Ctrl+P)"))
	{
		Stop();
	}
	ImGui::End();
}

void FEditor::DrawDockSpace()
{
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	// Named after the default layout's version, so that ini files saved with an older layout get this one.
	const ImGuiID DockSpaceId = ImHashStr("EditorLayout.5");
	// The default layout, unless the ini file brought one. Unreal's: the Outliner top right with the Details below it,
	// the Content Browser and the log along the bottom, the viewport in the middle.
	if (ImGui::DockBuilderGetNode(DockSpaceId) == nullptr)
	{
		ImGui::DockBuilderAddNode(DockSpaceId, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(DockSpaceId, MainViewport->WorkSize);
		ImGuiID Center = DockSpaceId;
		ImGuiID Details = 0;
		const ImGuiID Right = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Right, 0.25f, nullptr, &Center);
		const ImGuiID Outliner = ImGui::DockBuilderSplitNode(Right, ImGuiDir_Up, 0.4f, nullptr, &Details);
		const ImGuiID Bottom = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Down, 0.28f, nullptr, &Center);
		const ImGuiID Left = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Left, 0.25f, nullptr, &Center);
		ImGui::DockBuilderDockWindow(PlaceActorsPanelName, Left);
		ImGui::DockBuilderDockWindow(LandscapePanelName, Left);
		ImGui::DockBuilderDockWindow(OutlinerPanelName, Outliner);
		ImGui::DockBuilderDockWindow(DetailsPanelName, Details);
		ImGui::DockBuilderDockWindow(AnimationPanelName, Bottom);
		ImGui::DockBuilderDockWindow(ContentBrowserPanelName, Bottom);
		ImGui::DockBuilderDockWindow(OutputLogPanelName, Bottom);
		ImGui::DockBuilderDockWindow(ViewportPanelName, Center);
		ImGui::DockBuilderFinish(DockSpaceId);
	}
	ImGui::DockSpaceOverViewport(DockSpaceId, MainViewport);
}

bool FEditor::IsGestureActive() const
{
	return ImGui::IsAnyItemActive() || Viewport.GetGizmo().IsUsing() || Viewport.IsDraggingWidget() ||
		   Viewport.IsSculpting();
}

void FEditor::DrawPopups()
{
	if (bOpenConfirm)
	{
		ImGui::OpenPopup(ConfirmPopupName);
		bOpenConfirm = false;
	}
	if (bOpenPathPrompt)
	{
		const std::filesystem::path File = GetSuggestedFile(PromptRequest);
		PromptPath = File.empty() ? std::string() : PathToUtf8(File.lexically_relative(Assets.GetProjectRoot()));
		ImGui::OpenPopup(PromptRequest == EFileRequest::SavePrefab ? PrefabPopupName : ScenePopupName);
		bOpenPathPrompt = false;
	}
	if (bOpenExportPrompt)
	{
		ImGui::OpenPopup(ExportPopupName);
		bOpenExportPrompt = false;
	}
	if (bOpenNewClass)
	{
		NewClassError.clear();
		bFocusNewClassName = true;
		ImGui::OpenPopup(NewClassPopupName);
		bOpenNewClass = false;
	}
	DrawNewClassPopup();

	if (ImGui::BeginPopupModal(ConfirmPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("There are unsaved changes. Discard them?");
		for (const std::string& Unsaved : GetUnsaved(PendingAction))
		{
			ImGui::BulletText("%s", Unsaved.c_str());
		}
		if (!Session->IsModified() || (!Session->GetScenePath().empty() && !IsPlaying()))
		{
			if (ImGui::Button("Save"))
			{
				ImGui::CloseCurrentPopup();
				if (Session->IsModified())
				{
					Save();
				}
				for (FAssetEditor* const AssetEditor : AssetEditors)
				{
					if (PendingAction == EPendingAction::Quit && AssetEditor->IsOpen() && AssetEditor->IsModified())
					{
						AssetEditor->Save();
					}
				}
				// What cannot be saved stays open.
				RunAction(GetUnsaved(PendingAction).empty() ? PendingAction : EPendingAction::None);
				PendingAction = EPendingAction::None;
			}
			ImGui::SameLine();
		}
		if (ImGui::Button("Discard"))
		{
			ImGui::CloseCurrentPopup();
			RunAction(PendingAction);
			PendingAction = EPendingAction::None;
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
			PendingAction = EPendingAction::None;
		}
		ImGui::EndPopup();
	}

	if (ImGui::BeginPopupModal(PromptRequest == EFileRequest::SavePrefab ? PrefabPopupName : ScenePopupName,
							   nullptr,
							   ImGuiWindowFlags_AlwaysAutoResize))
	{
		const bool bOpens = PromptRequest == EFileRequest::OpenScene;
		ImGui::Text("%s (relative to the project):",
					bOpens										? "Scene to open"
					: PromptRequest == EFileRequest::SavePrefab ? "Save the prefab as"
																: "Save the scene as");
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(420.0f);
		bool bAccept = EditorInputText("##Path", PromptPath, ImGuiInputTextFlags_EnterReturnsTrue);
		bAccept |= ImGui::Button(bOpens ? "Open" : "Save");
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}
		else if (bAccept && !PromptPath.empty())
		{
			ImGui::CloseCurrentPopup();
			UseFile(PromptRequest, ResolveProjectPath(PromptPath));
		}
		ImGui::EndPopup();
	}

	if (ImGui::BeginPopupModal(ExportPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Export the game to the folder (relative to the project, or absolute):");
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(420.0f);
		bool bAccept = EditorInputText("##ExportPath", ExportPath, ImGuiInputTextFlags_EnterReturnsTrue);
		bAccept |= ImGui::Button("Export");
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}
		else if (bAccept && !ExportPath.empty())
		{
			ImGui::CloseCurrentPopup();
			ExportGame(ResolveProjectPath(ExportPath));
		}
		ImGui::EndPopup();
	}
}

void FEditor::DrawNewClassPopup()
{
	if (!ImGui::BeginPopupModal(NewClassPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}
	constexpr float FieldWidth = 420.0f;
	ImGui::TextUnformatted("Derive from");
	ImGui::SetNextItemWidth(FieldWidth);
	if (ImGui::BeginCombo("##Parent", NewClassParent.c_str()))
	{
		for (const UClass* Class : Gameplay.GetClasses().GetClasses())
		{
			if (Class->GetBlueprint() != nullptr)
			{
				continue;
			}
			if (ImGui::Selectable(Class->GetName().c_str(), Class->GetName() == NewClassParent))
			{
				NewClassParent = Class->GetName();
			}
			if (!Class->GetDescription().empty() && ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", Class->GetDescription().c_str());
			}
		}
		ImGui::EndCombo();
	}
	ImGui::TextUnformatted("Name, such as Door (C++ calls it ADoor, or UDoor if it is no actor)");
	if (bFocusNewClassName)
	{
		ImGui::SetKeyboardFocusHere();
		bFocusNewClassName = false;
	}
	ImGui::SetNextItemWidth(FieldWidth);
	bool bAccept = EditorInputText("##ClassName", NewClassName, ImGuiInputTextFlags_EnterReturnsTrue);
	if (!NewClassError.empty())
	{
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + FieldWidth);
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", NewClassError.c_str());
		ImGui::PopTextWrapPos();
	}
	bAccept |= ImGui::Button("Create");
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
	{
		ImGui::CloseCurrentPopup();
	}
	else if (bAccept)
	{
		const FClassTemplateResult Result = CreateClass(NewClassName, NewClassParent);
		NewClassError = Result.Error;
		bFocusNewClassName = !Result.bSuccess;
		if (Result.bSuccess)
		{
			NewClassName.clear();
			ImGui::CloseCurrentPopup();
			// So that the class can be used, and its file opens in a project that builds.
			Compile();
		}
	}
	ImGui::EndPopup();
}

std::vector<std::string> FEditor::GetUnsaved(EPendingAction Action) const
{
	std::vector<std::string> Unsaved;
	if (Session->IsModified())
	{
		Unsaved.emplace_back("The scene");
	}
	if (Action == EPendingAction::Quit)
	{
		for (const FAssetEditor* const AssetEditor : AssetEditors)
		{
			if (AssetEditor->IsOpen() && AssetEditor->IsModified())
			{
				Unsaved.push_back(AssetEditor->GetReference());
			}
		}
	}
	return Unsaved;
}

bool FEditor::OpenAsset(const std::string& Path)
{
	if (IsMaterialFileName(Path))
	{
		MaterialEditor.Open(Path);
		return true;
	}
	if (Path.ends_with(BlueprintFileSuffix))
	{
		BlueprintEditor.Open(Path);
		return true;
	}
	return false;
}

bool FEditor::CreateAsset(const std::string& Path, const std::string& Parent)
{
	FJson Content;
	const bool bBlueprint = Path.ends_with(BlueprintFileSuffix);
	if (bBlueprint)
	{
		const std::string ClassName = GetBlueprintClassName(PathFromUtf8(Path));
		if (Gameplay.GetClasses().Find(ClassName) != nullptr)
		{
			PP_LOG(Editor, Error, "Cannot make %s: there is a class called %s", Path.c_str(), ClassName.c_str());
			return false;
		}
		FBlueprint Blueprint = MakeNewBlueprint();
		if (!Parent.empty())
		{
			Blueprint.Parent = GetBlueprintClassName(PathFromUtf8(Parent));
		}
		Content = WriteBlueprint(Blueprint);
	}
	else
	{
		Content = WriteMaterialDocument(Parent.empty() ? FMaterialDocument(MakeNewMaterial())
													   : FMaterialDocument(FMaterialChild{Parent, {}}));
	}
	if (!SaveJsonFile(Assets.GetProjectRoot() / PathFromUtf8(Path), Content))
	{
		PP_LOG(Editor, Error, "Cannot write %s", Path.c_str());
		return false;
	}
	if (bBlueprint)
	{
		Gameplay.ReloadBlueprints(IsPlaying());
	}
	ContentBrowser.Refresh();
	return OpenAsset(Path);
}

void FEditor::RunOrConfirm(EPendingAction Action)
{
	if (!GetUnsaved(Action).empty())
	{
		PendingAction = Action;
		bOpenConfirm = true;
		return;
	}
	RunAction(Action);
}

void FEditor::RunAction(EPendingAction Action)
{
	// Whatever replaces the scene or quits ends play first, so the play systems let go of the scene.
	if (Action != EPendingAction::None)
	{
		Stop();
	}
	switch (Action)
	{
		case EPendingAction::None:
			break;
		case EPendingAction::New:
			Session->NewScene();
			OpenedFrom.clear();
			break;
		case EPendingAction::Open:
			OpenScene(SceneToOpen);
			break;
		case EPendingAction::OpenPrefab:
		{
			std::vector<FOpenedFrom> Before = OpenedFrom;
			if (!Session->GetScenePath().empty())
			{
				Before.push_back({Session->GetScenePath(), Viewport.GetCamera()});
			}
			if (OpenScene(SceneToOpen))
			{
				OpenedFrom = std::move(Before);
				Session->SetSelection(Session->GetScene().GetRoots());
				Viewport.FrameSelection(*Session, *Renderer);
			}
			break;
		}
		case EPendingAction::Back:
		{
			std::vector<FOpenedFrom> Before = OpenedFrom;
			if (!Before.empty() && OpenScene(Before.back().File))
			{
				Viewport.GetCamera() = Before.back().Camera;
				Before.pop_back();
				OpenedFrom = std::move(Before);
			}
			break;
		}
		case EPendingAction::Quit:
			bWantsToQuit = true;
			break;
	}
}

void FEditor::CopySelection()
{
	const std::string Text = Session->CopyEntities(Session->GetSelectedEntities());
	if (!Text.empty())
	{
		ImGui::SetClipboardText(Text.c_str());
	}
}

void FEditor::CutSelection()
{
	const std::vector<FEntity> Selected = Session->GetSelectedEntities();
	const std::string Text = Session->CopyEntities(Selected);
	if (!Text.empty())
	{
		ImGui::SetClipboardText(Text.c_str());
		Session->DestroyEntities(Selected);
	}
}

void FEditor::PasteClipboard()
{
	const char* Text = ImGui::GetClipboardText();
	if (Text == nullptr || Text[0] == '\0')
	{
		return;
	}
	// Next to the selection (under its parent), or at the root.
	const FEntity Selected = Session->GetSelectedRoot();
	const FEntity Parent = Selected.IsNull() ? NullEntity : Session->GetScene().GetParent(Selected);
	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Pasted = Session->Paste(Text, Parent, Error, Warnings);
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "Paste: %s", Warning.c_str());
	}
	if (Pasted.IsNull() && !Error.empty())
	{
		PP_LOG(Editor, Error, "Cannot paste: the clipboard holds no entities (%s)", Error.c_str());
	}
}

void FEditor::SaveAs(const std::filesystem::path& File)
{
	if (Session->SaveSceneAs(File))
	{
		PP_LOG(Editor, Log, "Saved %s", PathToUtf8(File).c_str());
		ContentBrowser.Refresh();
	}
	else
	{
		PP_LOG(Editor, Error, "Cannot save %s", PathToUtf8(File).c_str());
	}
}

void FEditor::SavePrefab(const std::filesystem::path& File)
{
	std::string Error;
	if (Session->SavePrefab(Session->GetSelection(), File, Error))
	{
		PP_LOG(Editor, Log, "Saved the prefab %s", PathToUtf8(File).c_str());
		ContentBrowser.Refresh();
	}
	else
	{
		PP_LOG(Editor, Error, "Cannot save the prefab %s: %s", PathToUtf8(File).c_str(), Error.c_str());
	}
}

void FEditor::RequestSavePrefab()
{
	if (!IsPlaying() && Session->GetSelectedEntities().size() == 1)
	{
		RequestFile(EFileRequest::SavePrefab);
	}
}

void FEditor::OpenPrefab()
{
	const std::string Prefab = Session->GetPrefab(Session->GetSelection());
	if (!Prefab.empty() && !IsPlaying())
	{
		SceneToOpen = Assets.GetProjectRoot() / PathFromUtf8(Prefab);
		RunOrConfirm(EPendingAction::OpenPrefab);
	}
}

void FEditor::GoBack()
{
	if (CanGoBack())
	{
		RunOrConfirm(EPendingAction::Back);
	}
}

void FEditor::RequestFile(EFileRequest Request)
{
	if (FileDialogs.Open && FileDialogs.Save)
	{
		PendingDialog = Request;
		return;
	}
	bOpenPathPrompt = true;
	PromptRequest = Request;
}

void FEditor::UseFile(EFileRequest Request, const std::filesystem::path& File)
{
	switch (Request)
	{
		case EFileRequest::None:
			break;
		case EFileRequest::OpenScene:
			SceneToOpen = File;
			RunOrConfirm(EPendingAction::Open);
			break;
		case EFileRequest::SaveScene:
			SaveAs(File);
			break;
		case EFileRequest::SavePrefab:
			SavePrefab(File);
			break;
	}
}

std::filesystem::path FEditor::GetSuggestedFile(EFileRequest Request) const
{
	if (Request != EFileRequest::SavePrefab)
	{
		return Session->GetScenePath();
	}
	const FNameComponent* Name =
		Session->GetScene().GetRegistry().FindComponent<FNameComponent>(Session->GetSelection());
	std::string FileName = Name != nullptr && !Name->Name.empty() ? Name->Name : std::string("Untitled");
	for (char& Character : FileName)
	{
		// What some system does not allow in the names of files.
		if (static_cast<uint8>(Character) < 32 ||
			std::string_view("<>:\"/\\|?*").find(Character) != std::string_view::npos)
		{
			Character = '_';
		}
	}
	std::error_code Error;
	const std::filesystem::path Folder = Assets.GetProjectRoot() / "Prefabs";
	return (std::filesystem::is_directory(Folder, Error) ? Folder : Assets.GetProjectRoot()) /
		   PathFromUtf8(FileName + ".prefab.json");
}

void FEditor::RunFileDialog()
{
	if (bPendingExportDialog)
	{
		bPendingExportDialog = false;
		FFileDialogDesc Desc;
		Desc.DefaultFolder = Assets.GetProjectRoot();
		const FFileDialogChoice Choice = FileDialogs.PickFolder(Desc);
		if (Choice.Result == EFileDialogResult::Chosen)
		{
			ExportGame(Choice.Path);
		}
		else if (Choice.Result == EFileDialogResult::Failed)
		{
			PP_LOG(
				Editor, Warning, "No folder dialog could be shown (%s): type the path instead", Choice.Error.c_str());
			bOpenExportPrompt = true;
		}
	}
	const EFileRequest Request = std::exchange(PendingDialog, EFileRequest::None);
	if (Request == EFileRequest::None)
	{
		return;
	}
	std::filesystem::path Suggested = GetSuggestedFile(Request);
	if (Suggested.empty())
	{
		Suggested = Assets.GetProjectRoot() / "Untitled.scene.json";
	}
	FFileDialogDesc Desc;
	Desc.Filters = {{Request == EFileRequest::SavePrefab ? "Prefab" : "Scene", "json"}};
	Desc.DefaultFolder = Suggested.parent_path();
	Desc.DefaultName = PathToUtf8(Suggested.filename());
	const FFileDialogChoice Choice =
		Request == EFileRequest::OpenScene ? FileDialogs.Open(Desc) : FileDialogs.Save(Desc);
	switch (Choice.Result)
	{
		case EFileDialogResult::Chosen:
			UseFile(Request, Choice.Path);
			break;
		case EFileDialogResult::Cancelled:
			break;
		case EFileDialogResult::Failed:
			PP_LOG(Editor, Warning, "No file dialog could be shown (%s): type the path instead", Choice.Error.c_str());
			bOpenPathPrompt = true;
			PromptRequest = Request;
			break;
	}
}

void FEditor::Save()
{
	if (IsPlaying())
	{
		PP_LOG(Editor, Warning, "Stop playing to save: the scene being played is not the one being edited");
		return;
	}
	if (Session->GetScenePath().empty())
	{
		RequestFile(EFileRequest::SaveScene);
		return;
	}
	if (Session->SaveScene())
	{
		PP_LOG(Editor, Log, "Saved %s", PathToUtf8(Session->GetScenePath()).c_str());
	}
	else
	{
		PP_LOG(Editor, Error, "Cannot save %s", PathToUtf8(Session->GetScenePath()).c_str());
	}
}

void FEditor::RequestExportGame()
{
	if (FileDialogs.PickFolder)
	{
		bPendingExportDialog = true;
		return;
	}
	bOpenExportPrompt = true;
}

FGameExportResult FEditor::ExportGame(const std::filesystem::path& Folder)
{
	const std::filesystem::path Output = Folder.is_absolute() ? Folder : Assets.GetProjectRoot() / Folder;
	FGameExportResult Result;
	if (!CanExportGame())
	{
		Result.Error = "This editor has no Player app to export games with";
	}
	else
	{
		FGameExportDesc Desc;
		Desc.ProjectRoot = Assets.GetProjectRoot();
		Desc.OutputFolder = Output;
		Desc.PlayerExecutable = PlayerExecutable;
		Desc.GameModule = GameModuleFile;
		Desc.DotNetRoot = DotNetRoot;
		// Also those that no scene had in this run.
		const std::vector<std::string> Problems = Materials.GetCompiler().CompileAll();
		Result = ::ExportGame(Desc);
		Result.Warnings.insert(Result.Warnings.begin(), Problems.begin(), Problems.end());
	}
	if (Result.bSuccess)
	{
		if (const std::string Problem = GiveGameIcon(Assets.GetProjectRoot(), Result.Executable); !Problem.empty())
		{
			Result.Warnings.push_back(Problem);
		}
	}
	if (Result.bSuccess && Session->IsModified())
	{
		Result.Warnings.push_back("The open scene has unsaved changes, which the game does not have: save, then export "
								  "again");
	}
	if constexpr (bIsDebugBuild)
	{
		// The player is of the editor's own build.
		if (Result.bSuccess)
		{
			Result.Warnings.push_back("This is a debug build of the engine, so the game is slow and may not start on "
									  "other machines: export it with a release build to give it to others");
		}
	}
	for (const std::string& Warning : Result.Warnings)
	{
		PP_LOG(Editor, Warning, "Export: %s", Warning.c_str());
	}
	if (!Result.bSuccess)
	{
		PP_LOG(Editor, Error, "Cannot export the game: %s", Result.Error.c_str());
		return Result;
	}
	PP_LOG(Editor,
		   Log,
		   "Exported the game to %s (%zu files): run %s",
		   PathToUtf8(Output).c_str(),
		   Result.Files.size(),
		   PathToUtf8(Result.Executable).c_str());
	const std::filesystem::path Relative = Output.lexically_relative(Assets.GetProjectRoot());
	ExportPath = !Relative.empty() && *Relative.begin() != ".." ? PathToUtf8(Relative) : PathToUtf8(Output);
	ContentBrowser.Refresh();
	return Result;
}

std::filesystem::path FEditor::ResolveProjectPath(const std::string& Path) const
{
	const std::filesystem::path File(std::u8string(Path.begin(), Path.end()));
	return File.is_absolute() ? File : Assets.GetProjectRoot() / File;
}
