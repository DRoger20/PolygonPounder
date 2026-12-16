#include "Editor/Editor.h"

#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/ProjectTemplate.h"
#include "Gameplay/GameModule.h"
#include "Graphics/RendererAssets.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

namespace
{
constexpr const char* ConfirmPopupName = "Unsaved Changes";
constexpr const char* PathPopupName = "Scene File";
constexpr const char* ExportPopupName = "Export Game";
constexpr const char* NewClassPopupName = "New C++ Class";
} // namespace

FEditor::FEditor(FRenderDevice& InDevice, const FEditorDesc& Desc)
	: Device(InDevice), Assets(Desc.ProjectRoot), GameBuild(Desc.GameBuild), Viewport(Desc.TargetFormat),
	  ContentBrowser(Desc.ProjectRoot), PlaySystems(Desc.PlaySystems), PlayerExecutable(Desc.PlayerExecutable)
{
}

std::unique_ptr<FEditor> FEditor::Create(FRenderDevice& Device, FWindow* Window, const FEditorDesc& Desc)
{
	std::unique_ptr<FEditor> Editor(new FEditor(Device, Desc));
	FEditorLog& Log = Editor->Log;
	FLog::SetSink(
		[&Log](ELogVerbosity Verbosity, const char* Category, const std::string& Message)
		{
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
	RegisterRendererAssets(Editor->Assets, *Editor->Renderer);

	FUiContextDesc UiDesc;
	UiDesc.bDocking = true;
	UiDesc.IniPath = Desc.IniPath;
	Editor->Ui = FUiContext::Create(Device, Window, UiDesc);
	if (!Editor->Ui)
	{
		return nullptr;
	}
	Editor->Session = std::make_unique<FEditorSession>(Editor->Types, &Editor->Assets);
	return Editor;
}

FEditor::~FEditor()
{
	// The play systems may hold on to the scene and log while letting go.
	Stop();
	FLog::SetSink(nullptr);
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
		if (Scripting != nullptr && Scripting->HaveScriptsChanged())
		{
			PP_LOG(Editor, Log, "The script assemblies changed on disk: reloading them");
			Scripting->ReloadScripts(PlayScene);
		}
	}

	// The systems run before the panels are built, so they show this frame's state.
	if (PlayLoop != nullptr && (!bPaused || bStepRequested))
	{
		TickPlay(bStepRequested ? PlayFixedDeltaSeconds : DeltaSeconds);
		bStepRequested = false;
	}

	const nvrhi::TextureDesc& TargetDesc = Target->getDesc();
	Ui->BeginFrame(DeltaSeconds,
				   glm::ivec2(static_cast<int32>(TargetDesc.width), static_cast<int32>(TargetDesc.height)));

	DrawMenuBar();
	DrawDockSpace();
	DrawHierarchyPanel(*Session, &Assets);
	DrawInspectorPanel(*Session, &Assets, Scripting, &Gameplay);
	Viewport.Draw(*Session, *Renderer, Device);
	if (std::optional<std::filesystem::path> Path = ContentBrowser.Draw())
	{
		SceneToOpen = std::move(*Path);
		RunOrConfirm(EPendingAction::Open);
	}
	DrawLogPanel(Log);

	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RunOrConfirm(EPendingAction::New);
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RequestSceneFile(false);
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal))
	{
		Save();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, ImGuiInputFlags_RouteGlobal) && !IsPlaying())
	{
		RequestSceneFile(true);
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
	// Text fields take Ctrl+Z for themselves (their routes win over global ones). A gesture in progress keeps its
	// changes until it ends.
	const bool bGesture = ImGui::IsAnyItemActive() || Viewport.GetGizmo().IsUsing();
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
	// The clipboard keys belong to a text field while one is being typed in.
	const bool bTyping = ImGui::GetIO().WantTextInput;
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C, ImGuiInputFlags_RouteGlobal) && !bTyping && !bGesture)
	{
		CopySelection();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_X, ImGuiInputFlags_RouteGlobal) && !bTyping && !bGesture)
	{
		CutSelection();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V, ImGuiInputFlags_RouteGlobal) && !bTyping && !bGesture)
	{
		PasteClipboard();
	}
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, ImGuiInputFlags_RouteGlobal) && !bTyping && !bGesture)
	{
		Session->DuplicateEntity(Session->GetSelection());
	}
	DrawPopups();
	// Once no gesture holds them, the frame's edits (a gizmo drag, a dragged number, a typed name) become one undo
	// step.
	if (Session->HasUncommittedChanges() && !ImGui::IsAnyItemActive() && !Viewport.GetGizmo().IsUsing())
	{
		Session->Commit();
	}

	nvrhi::IDevice* NvDevice = Device.GetDevice();
	nvrhi::CommandListHandle CommandList = NvDevice->createCommandList();
	CommandList->open();
	CommandList->clearTextureFloat(Target, nvrhi::AllSubresources, nvrhi::Color(0.08f, 0.08f, 0.09f, 1.0f));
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
	PlayLoop = std::make_unique<FEngineLoop>(PlayFixedDeltaSeconds);
	if (PlaySystems)
	{
		PlaySystems(Session->GetScene(), *PlayLoop);
	}
	bPaused = false;
	bStepRequested = false;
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
	Session->EndPlay();
	bPaused = false;
	bStepRequested = false;
	PP_LOG(Editor, Log, "Stopped playing; the scene is back as it was");
	Gameplay.OnPlayStopped();
	return true;
}

void FEditor::SetPaused(bool bInPaused)
{
	bPaused = IsPlaying() && bInPaused;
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
		TickPlay(DeltaSeconds);
		GameInput.BeginFrame();
	}
	return true;
}

void FEditor::TickPlay(double DeltaSeconds)
{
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
			RequestSceneFile(false);
		}
		if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, bEditing))
		{
			Save();
		}
		if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S", false, bEditing))
		{
			RequestSceneFile(true);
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
			Session->DuplicateEntity(Session->GetSelection());
		}
		if (ImGui::MenuItem("Delete", "Del", false, bSelected))
		{
			Session->DestroyEntity(Session->GetSelection());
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
	DrawPlayControls();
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

void FEditor::DrawPlayControls()
{
	// In the middle of the menu bar.
	const ImGuiStyle& Style = ImGui::GetStyle();
	const auto ButtonWidth = [&Style](const char* Label)
	{ return ImGui::CalcTextSize(Label).x + Style.FramePadding.x * 2.0f + Style.ItemSpacing.x; };
	const char* PauseLabel = bPaused ? "Resume" : "Pause";
	const char* CompileLabel = IsCompiling() ? "Compiling..." : "Compile";
	const float PlayWidth =
		IsPlaying() ? ButtonWidth("Stop") + ButtonWidth(PauseLabel) + ButtonWidth("Step") : ButtonWidth("Play");
	const float Width = ButtonWidth(CompileLabel) + PlayWidth;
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
	if (!IsPlaying())
	{
		if (ImGui::Button("Play"))
		{
			Play();
		}
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Run the scene's systems (Ctrl+P); Stop brings the scene back as it is now");
		}
		return;
	}
	if (ImGui::Button("Stop"))
	{
		Stop();
		return;
	}
	if (ImGui::Button(PauseLabel))
	{
		SetPaused(!bPaused);
	}
	ImGui::BeginDisabled(!bPaused);
	if (ImGui::Button("Step"))
	{
		StepFrame();
	}
	ImGui::EndDisabled();
}

void FEditor::DrawDockSpace()
{
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	const ImGuiID DockSpaceId = ImHashStr("EditorDockSpace");
	// The default layout, unless the ini file brought one: tree left, inspector right, files and log below.
	if (ImGui::DockBuilderGetNode(DockSpaceId) == nullptr)
	{
		ImGui::DockBuilderAddNode(DockSpaceId, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(DockSpaceId, MainViewport->WorkSize);
		ImGuiID Center = DockSpaceId;
		const ImGuiID Left = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Left, 0.2f, nullptr, &Center);
		const ImGuiID Right = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Right, 0.28f, nullptr, &Center);
		const ImGuiID Bottom = ImGui::DockBuilderSplitNode(Center, ImGuiDir_Down, 0.28f, nullptr, &Center);
		ImGui::DockBuilderDockWindow(HierarchyPanelName, Left);
		ImGui::DockBuilderDockWindow(InspectorPanelName, Right);
		ImGui::DockBuilderDockWindow(ContentPanelName, Bottom);
		ImGui::DockBuilderDockWindow(LogPanelName, Bottom);
		ImGui::DockBuilderDockWindow(ViewportPanelName, Center);
		ImGui::DockBuilderFinish(DockSpaceId);
	}
	ImGui::DockSpaceOverViewport(DockSpaceId, MainViewport);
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
		const std::filesystem::path& ScenePath = Session->GetScenePath();
		PromptPath =
			ScenePath.empty() ? std::string() : PathToUtf8(ScenePath.lexically_relative(Assets.GetProjectRoot()));
		ImGui::OpenPopup(PathPopupName);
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
		ImGui::TextUnformatted("The scene has unsaved changes. Discard them?");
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

	if (ImGui::BeginPopupModal(PathPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted(bPromptSaves ? "Save the scene as (relative to the project):"
											: "Scene to open (relative to the project):");
		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(420.0f);
		bool bAccept = EditorInputText("##Path", PromptPath, ImGuiInputTextFlags_EnterReturnsTrue);
		bAccept |= ImGui::Button(bPromptSaves ? "Save" : "Open");
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}
		else if (bAccept && !PromptPath.empty())
		{
			ImGui::CloseCurrentPopup();
			const std::filesystem::path File = ResolveProjectPath(PromptPath);
			if (bPromptSaves)
			{
				SaveAs(File);
			}
			else
			{
				SceneToOpen = File;
				RunOrConfirm(EPendingAction::Open);
			}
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
	ImGui::TextUnformatted("Name, such as Door (C++ calls it ADoor, or UDoor if it is a component)");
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

void FEditor::RunOrConfirm(EPendingAction Action)
{
	if (Session->IsModified())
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
			break;
		case EPendingAction::Open:
			OpenScene(SceneToOpen);
			break;
		case EPendingAction::Quit:
			bWantsToQuit = true;
			break;
	}
}

void FEditor::CopySelection()
{
	const std::string Text = Session->CopyEntity(Session->GetSelection());
	if (!Text.empty())
	{
		ImGui::SetClipboardText(Text.c_str());
	}
}

void FEditor::CutSelection()
{
	const FEntity Selected = Session->GetSelection();
	const std::string Text = Session->CopyEntity(Selected);
	if (!Text.empty())
	{
		ImGui::SetClipboardText(Text.c_str());
		Session->DestroyEntity(Selected);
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
	const FEntity Selected = Session->GetSelection();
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

void FEditor::RequestSceneFile(bool bSave)
{
	if (FileDialogs.Open && FileDialogs.Save)
	{
		PendingDialogSaves = bSave;
		return;
	}
	bOpenPathPrompt = true;
	bPromptSaves = bSave;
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
	if (!PendingDialogSaves)
	{
		return;
	}
	const bool bSave = *PendingDialogSaves;
	PendingDialogSaves.reset();
	FFileDialogDesc Desc;
	Desc.Filters = {{"Scene", "json"}};
	const std::filesystem::path& ScenePath = Session->GetScenePath();
	Desc.DefaultFolder = ScenePath.empty() ? Assets.GetProjectRoot() : ScenePath.parent_path();
	Desc.DefaultName = ScenePath.empty() ? std::string("Untitled.scene.json") : PathToUtf8(ScenePath.filename());
	const FFileDialogChoice Choice = bSave ? FileDialogs.Save(Desc) : FileDialogs.Open(Desc);
	switch (Choice.Result)
	{
		case EFileDialogResult::Chosen:
			if (bSave)
			{
				SaveAs(Choice.Path);
			}
			else
			{
				SceneToOpen = Choice.Path;
				RunOrConfirm(EPendingAction::Open);
			}
			break;
		case EFileDialogResult::Cancelled:
			break;
		case EFileDialogResult::Failed:
			PP_LOG(Editor, Warning, "No file dialog could be shown (%s): type the path instead", Choice.Error.c_str());
			bOpenPathPrompt = true;
			bPromptSaves = bSave;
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
		RequestSceneFile(true);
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
		Result = ::ExportGame(Desc);
	}
	if (Result.bSuccess && Session->IsModified())
	{
		Result.Warnings.push_back("The open scene has unsaved changes, which the game does not have: save, then export "
								  "again");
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
