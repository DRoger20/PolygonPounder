#pragma once

#include "Core/AssetManager.h"
#include "Core/Reflection.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Ui/UiContext.h"

#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <memory>
#include <string>

class FWindow;

struct FEditorDesc
{
	/** The project folder: the content browser shows it and asset references are relative to it. */
	std::filesystem::path ProjectRoot;
	/** Where the window layout is kept between runs; empty keeps nothing (tests, screenshots). */
	std::string IniPath;
	/** The format of the frames passed to Frame (the swapchain's, or an offscreen target's). */
	nvrhi::Format TargetFormat = nvrhi::Format::RGBA8_UNORM;
};

/**
 * The scene editor: a docked layout of the hierarchy, inspector, viewport, content browser and log panels under a
 * File menu (New, Open, Save, Save As, Quit). It owns everything it needs: the type registry (engine types), the
 * asset manager for the project, a renderer, the UI context and the session. While it exists, engine log messages go
 * to its log panel (warnings and errors are also written to stderr).
 *
 * Scene files are chosen by typing a project relative path; changes are confirmed before they would be lost.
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

	FEditorSession& GetSession() { return *Session; }
	FEditorLog& GetLog() { return Log; }
	FRenderer& GetRenderer() { return *Renderer; }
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
	void DrawDockSpace();
	void DrawPopups();
	/** Runs Action now, or after asking when the scene has unsaved changes. */
	void RunOrConfirm(EPendingAction Action);
	void RunAction(EPendingAction Action);
	void Save();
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

	EPendingAction PendingAction = EPendingAction::None;
	/** Popups to open this frame (ImGui opens popups from the same ID stack that draws them). */
	bool bOpenConfirm = false;
	bool bOpenPathPrompt = false;
	/** The path prompt saves (Save As) rather than opens. */
	bool bPromptSaves = false;
	std::string PromptPath;
	std::filesystem::path SceneToOpen;
	bool bWantsToQuit = false;
};
