#pragma once

#include "Core/AssetManager.h"
#include "Core/NavigationTypes.h"
#include "Editor/EditorCamera.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorScripting.h"
#include "Editor/EditorSession.h"
#include "Editor/EntityVisuals.h"
#include "Editor/PlaceActors.h"
#include "Editor/TransformGizmo.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"

#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/*
 * The editor's panels. Each draws one ImGui window into the current frame and changes the scene only through the
 * session. Drag and drop payloads between them: EditorDragEntity (an FEntity), EditorDragAsset (a project relative
 * path, without a terminating NUL) and EditorDragPlaceActor (a prefab document as text, from the Place Actors panel).
 */

inline constexpr const char* EditorDragEntity = "PP_ENTITY";
inline constexpr const char* EditorDragAsset = "PP_ASSET";
inline constexpr const char* EditorDragPlaceActor = "PP_PLACE_ACTOR";

// The panels' window names, which are Unreal's.
inline constexpr const char* OutlinerPanelName = "Outliner";
inline constexpr const char* DetailsPanelName = "Details";
inline constexpr const char* ViewportPanelName = "Viewport";
inline constexpr const char* ContentBrowserPanelName = "Content Browser";
inline constexpr const char* OutputLogPanelName = "Output Log";
inline constexpr const char* PlaceActorsPanelName = "Place Actors";

/**
 * Starts a row of a table with two columns: the name of a setting in the first, with its description as a tooltip, and
 * room for the widget that follows in the second, all of its width.
 */
void BeginPropertyRow(const char* Name, const std::string& Description);

/** ImGui::InputText over a std::string, which grows as needed. Hint is shown greyed while it is empty. */
bool EditorInputText(const char* Label,
					 std::string& Text,
					 ImGuiInputTextFlags Flags = ImGuiInputTextFlags_None,
					 const char* Hint = nullptr);

/**
 * ImGui::InputTextMultiline over a std::string, which grows as needed: Enter starts a new line. It is as high as the
 * text, up to a few lines, beyond which it scrolls.
 */
bool EditorInputMultiLineText(const char* Label, std::string& Text);

/**
 * A rotation as Unreal shows one: pitch, yaw and roll in degrees (FRotator's: around X, Y and Z). The angles set here
 * are kept with the widget while the rotation stays the one they make, so dragging one past 90 or 180 degrees goes on
 * as it started, rather than turning into another set of angles for the same rotation. Returns true in the frame it
 * changes the rotation.
 */
bool EditorInputRotation(const char* Label, glm::quat& Rotation);

/**
 * A set of 32 things, one for each bit: shows the numbers (from 0) of those in it, and opens a list of all to tick.
 * Returns true in the frame the set changes.
 */
bool EditorInputBits(const char* Label, uint32& Bits);

/**
 * The Outliner: the scene's entities as a tree. Click to select, drag an entity onto another to parent it (or onto the
 * empty space below to make it a root), drop a prefab file from the content browser to instantiate it, and use the
 * context menus to create, duplicate and delete. Problems (a prefab that fails to load) are logged. Dropped paths are
 * relative to the root of Assets (or to the working directory without one). Returns true when the entity that is
 * selected then is to be saved as a prefab: asking for a file is the caller's.
 */
bool DrawOutlinerPanel(FEditorSession& Session, const FAssetManager* Assets);

/**
 * The Details panel: the selected entity's name and components, every reflected property editable with a widget for its
 * type: numbers, vectors (colour pickers for colours), rotations as pitch, yaw and roll (EditorInputRotation), text,
 * enum menus, entity references (drop an entity from the hierarchy), asset references (type a project path or drop a
 * file; Assets resolves them) and the lists of scripts and C++ classes with their fields (Scripting and Gameplay know
 * which there are). Components can be added and removed (except the Transform).
 */
void DrawDetailsPanel(FEditorSession& Session,
					  FAssetManager* Assets,
					  IEditorScripting* Scripting = nullptr,
					  IEditorScripting* Gameplay = nullptr);

/** How a field of a script entry shows in the inspector. */
struct FScriptFieldRow
{
	enum class EState : uint8
	{
		/** The class's own value: the entry saves none. */
		Default,
		/** A value the entry saves. */
		Saved,
		/** A value the entry saves, but the class has no field of that name and type (new instances skip it). */
		Stale,
	};

	std::string Name;
	FDynamicValue Value;
	EState State = EState::Default;
};

/**
 * The rows the inspector shows for a script entry. With the class's description (IEditorScripting::DescribeScript),
 * every field of the class in its order, with the entry's saved value where it has one of the field's type and the
 * class's value otherwise, then the saved values that match no field. Without one, the saved values.
 */
std::vector<FScriptFieldRow> GetScriptFieldRows(const FScriptEntry& Entry, const std::vector<FScriptField>* Described);

/**
 * The classes there are, under a filter, for the inside of an open popup. Picking one sets ClassName and closes
 * the popup. True when a different class was picked.
 */
bool DrawScriptClassPicker(IEditorScripting& Scripting, std::string& ClassName);

/** Saves a value for one of the entry's fields, replacing a value saved before. */
void SetScriptFieldValue(FScriptEntry& Entry, const std::string& Name, const FDynamicValue& Value);

/** Removes the entry's saved value for a field, so new instances start with the class's own; false if it had none. */
bool ResetScriptField(FScriptEntry& Entry, std::string_view Name);

/** The Output Log: the log, coloured by verbosity, with a filter and a button to clear it. */
void DrawOutputLogPanel(FEditorLog& Log);

/**
 * The project's files. Folders are browsed with a click, files can be dragged (EditorDragAsset), and double clicking a
 * scene file (*.scene.json) asks to open it.
 */
class FContentBrowser
{
public:
	explicit FContentBrowser(std::filesystem::path InRoot);

	/** Draws the panel. Returns a project file the user asked to open as a scene. */
	std::optional<std::filesystem::path> Draw();

	/** The folder shown, relative to the project root ("" for the root). */
	const std::string& GetFolder() const { return Folder; }

	/** Shows a folder (relative to the project root); false, changing nothing, if it is not a folder in the project. */
	bool OpenFolder(const std::string& RelativeFolder);

	/** The folder's entries as shown: folders first, then files, each sorted by name. Refreshed when it changes. */
	struct FEntry
	{
		std::string Name;
		bool bFolder = false;
	};
	const std::vector<FEntry>& GetEntries() const { return Entries; }

	/** Reads the folder again (the panel does when asked and when the folder changes). */
	void Refresh();

private:
	std::filesystem::path Root;
	std::string Folder;
	std::vector<FEntry> Entries;
};

/** The nav mesh as triangles to be shown over the scene (FRenderView::Overlay): a little above the ground it is on. */
std::vector<glm::vec3> MakeNavMeshOverlay(const INavigationSystem& Navigation);

/**
 * The scene as the editor camera sees it, rendered into a texture the size of the panel. Click to select what is under
 * the mouse (nothing clears the selection), and drag the selection's gizmo handles to move, rotate or scale it (W, E
 * and R, or the toolbar, switch between them; hold Ctrl to snap). Delete deletes the selection. The camera works as
 * Unreal's: hold the right mouse button to look around and fly with W, A, S and D (Q and E go down and up, the wheel
 * changes the speed); drag with Alt and the left button to orbit, with Alt and the right to come closer or go away,
 * and with the middle button to pan; scroll to zoom. The selection and its children are outlined, and F frames their
 * meshes. Widgets are over the scene as in the game: the mouse drags them, and only those in the world (EWidgetSpace)
 * have the gizmo. While the scene plays, the keyboard belongs to the game when the viewport has focus, unless the
 * camera flies. Drop something from the Place Actors panel, or a prefab or model file from the Content Browser, to
 * place it where the mouse points (GetPlacement).
 */
class FViewportPanel
{
public:
	/** TargetFormat is the format of the frame the UI is drawn into, so the scene's colours come out right on it. */
	explicit FViewportPanel(nvrhi::Format InTargetFormat) : TargetFormat(InTargetFormat) {}

	/**
	 * Assets, when given, is the project's: dropped files are relative to its root. Navigation, when given, is kept up
	 * to date with the scene while the nav mesh shows.
	 */
	void Draw(FEditorSession& Session,
			  FRenderer& Renderer,
			  FRenderDevice& Device,
			  const FAssetManager* Assets = nullptr,
			  INavigationSystem* Navigation = nullptr);

	FEditorCamera& GetCamera() { return Camera; }
	FTransformGizmo& GetGizmo() { return Gizmo; }
	const FTransformGizmo& GetGizmo() const { return Gizmo; }

	/**
	 * Shows the scene through its camera (FScene::FindViewCamera), as the game sees it (a message says so if it has
	 * neither one nor a user interface), instead of through the editor camera. The gizmo, picking and camera controls
	 * are off meanwhile. A toolbar button too.
	 */
	void SetUseSceneCamera(bool bUse) { bSceneCamera = bUse; }
	bool IsUsingSceneCamera() const { return bSceneCamera; }

	/** True when the viewport had keyboard focus in the last frame drawn. */
	bool IsFocused() const { return bFocused; }
	/** Gives the viewport the keyboard focus in the next frame drawn, as starting to play does. */
	void RequestFocus() { bFocusRequested = true; }
	/** While a game has the keys, the arrow keys and Space do not go through the viewport's buttons too. */
	void SetGameHasKeys(bool bHasKeys) { bGameHasKeys = bHasKeys; }
	/** True when the last frame drawn had a left click on the scene's image, not on the toolbar or a gizmo handle. */
	bool WasSceneClicked() const { return bSceneClicked; }

	/** True while the right mouse button flies the camera, which then has the keyboard. */
	bool IsFlying() const { return DragMode == EDragMode::Look; }

	/** The size of the scene's image in the last frame drawn, in pixels. */
	const glm::vec2& GetImageSize() const { return ImageSize; }
	/** Its top left in the window. */
	const glm::vec2& GetImageOrigin() const { return ImageOrigin; }

	/**
	 * Where something put at a pixel of the scene's image (from its top left) goes: in the world, where the editor
	 * camera sees the ground there (FEditorCamera::GetGroundPoint), and widgets that far from the middle of the screen.
	 */
	FPlacementOffset GetPlacement(const glm::vec2& Pixel) const;

	/**
	 * Shows the user interface over the scene (FRenderView::bDrawWidgets), where its widgets can be selected and
	 * dragged. Without it, what they cover is in reach. A toolbar button too; the scene's camera always shows it.
	 */
	void SetShowWidgets(bool bShow) { bShowWidgets = bShow; }
	bool IsShowingWidgets() const { return bShowWidgets; }

	/**
	 * Shows the nav mesh over the scene, or says why there is none, through the editor camera: where characters can
	 * walk. The P key and a toolbar button too. It also shows while a box that asks for one (NavMeshBounds) is
	 * selected.
	 */
	void SetShowNavMesh(bool bShow) { bShowNavMesh = bShow; }
	bool IsShowingNavMesh() const { return bShowNavMesh; }

	/** True while the mouse drags the selected widget: a gesture, whose changes are one undo step. */
	bool IsDraggingWidget() const { return DragMode == EDragMode::Widget; }

	/** The texture the scene was last rendered into (null before the first frame). */
	nvrhi::ITexture* GetSceneTexture() const { return SceneTexture; }

private:
	/** A drag in progress, of the camera or a widget: it started over the viewport and lasts while its button is held.
	 */
	enum class EDragMode : uint8
	{
		None,
		/** The right button: looking around and flying. */
		Look,
		/** Alt and the left button. */
		Orbit,
		/** Alt and the right button. */
		Dolly,
		/** The middle button. */
		Pan,
		/** The left button on a widget: moving it. */
		Widget,
	};

	void AcceptDrops(FEditorSession& Session, const FAssetManager* Assets, const glm::vec2& Origin);
	/** Puts the nav mesh into View, or a message at the bottom of the image if there is none. */
	void ShowNavMesh(const FScene& Scene, INavigationSystem& Navigation, FRenderView& View);
	/**
	 * Puts an icon for each light and particle system into View, and lines over the image that show what the selected
	 * one shines on or comes from.
	 */
	void ShowEntityVisuals(const FScene& Scene, FEntity Selected, FRenderer& Renderer, FRenderView& View);

	nvrhi::Format TargetFormat;
	nvrhi::TextureHandle SceneTexture;
	glm::vec2 ImageOrigin{0.0f};
	glm::vec2 ImageSize{1.0f};
	FEditorCamera Camera;
	FTransformGizmo Gizmo;
	EDragMode DragMode = EDragMode::None;
	/** FWidgetComponent::Position of the widget being dragged before the drag. */
	glm::vec2 DragStart{0.0f};
	bool bSceneCamera = false;
	bool bShowWidgets = true;
	bool bShowNavMesh = false;
	/** The nav mesh as it is shown, and which one it is (INavigationSystem::GetBuildCount). */
	std::vector<glm::vec3> NavMeshOverlay;
	std::optional<uint64> NavMeshBuild;
	/** By EEntityIcon; made in the first frame. */
	std::array<FTextureId, NumEntityIcons> IconTextures{
		InvalidTextureId, InvalidTextureId, InvalidTextureId, InvalidTextureId};
	bool bFocused = false;
	bool bFocusRequested = false;
	bool bGameHasKeys = false;
	bool bSceneClicked = false;
};
