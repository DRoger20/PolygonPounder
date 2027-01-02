#pragma once

#include "Core/AssetManager.h"
#include "Core/NavigationTypes.h"
#include "Editor/EditorCamera.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorScripting.h"
#include "Editor/EditorSession.h"
#include "Editor/EntityVisuals.h"
#include "Editor/LandscapeEditing.h"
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
 * session. Drag and drop payloads between them: EditorDragEntity (one FEntity or several in a row, the one that the
 * mouse has first), EditorDragAsset (a project relative path, without a terminating NUL) and EditorDragPlaceActor (a
 * prefab document as text, from the Place Actors panel).
 */

inline constexpr const char* EditorDragEntity = "PP_ENTITY";
inline constexpr const char* EditorDragAsset = "PP_ASSET";
inline constexpr const char* EditorDragPlaceActor = "PP_PLACE_ACTOR";

// The panels' window names, which are Unreal's.
inline constexpr const char* OutlinerPanelName = "Outliner";
inline constexpr const char* DetailsPanelName = "Details";
inline constexpr const char* ViewportPanelName = "Viewport";
inline constexpr const char* OutputLogPanelName = "Output Log";
inline constexpr const char* PlaceActorsPanelName = "Place Actors";

/** What the colour of a setting's name says. */
enum class EPropertyMark : uint8
{
	None,
	/** The value is only that of one of several entities, and others have another. */
	Mixed,
	/** The value is not that of the prefab that the entity is an instance of. There is room for a button after it. */
	Changed,
};

/** Begins such a table, for the rows of a window that edits a file. ImGui::EndTable ends it, unless this is false. */
bool BeginPropertyRows(float NameWeight = 2.0f);

/**
 * Starts a row of a table with two columns: the name of a setting in the first, with its description as a tooltip, and
 * room for the widget that follows in the second, all of its width.
 */
void BeginPropertyRow(const char* Name, const std::string& Description, EPropertyMark Mark = EPropertyMark::None);

/** What a panel asks of the editor about the prefab of the entity that is selected then. */
enum class EPrefabRequest : uint8
{
	None,
	/** To ask for a file, and save the entity there as a prefab. */
	SaveAs,
	/** To open the prefab that it is an instance of. */
	Open,
};

/** The path that a drop of EditorDragAsset has. */
std::string ReadAssetPayload(const ImGuiPayload& Payload);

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
 * The Outliner: the scene's entities as a tree. Click to select, with Ctrl to add or take out one and with Shift to
 * select all from the last one to this. What is selected elsewhere is scrolled into view. Drag an entity, or all that
 * are selected with it, onto another to parent it (or onto the empty space below to make it a root), drop a prefab file
 * from the content browser to instantiate it, and use the context menus to create, duplicate, group and delete.
 * Problems (a prefab that fails to load) are logged. Dropped paths are relative to the root of Assets (or to the
 * working directory without one). Renderer, when given, knows how large things are, for where a group stands
 * (GroupSelection).
 *
 * Instances of prefabs have a colour of their own, and their menus what can be done with them (FEditorSession).
 */
EPrefabRequest
DrawOutlinerPanel(FEditorSession& Session, const FAssetManager* Assets, const FRenderer* Renderer = nullptr);

/**
 * The Details panel: the selected entity's name and components, every reflected property editable with a widget for its
 * type: numbers, vectors (colour pickers for colours), rotations as pitch, yaw and roll (EditorInputRotation), text,
 * enum menus, entity references (drop an entity from the hierarchy), asset references (type a project path or drop a
 * file; Assets resolves them) and the lists of scripts and C++ classes with their fields (Scripting and Gameplay know
 * which there are). Components can be added and removed (except the Transform).
 *
 * With several entities selected it shows the components they all have, with the values of the one selected last. The
 * names of values that are not the same in all are coloured. What is changed is changed in all of them
 * (ApplyPropertyChange), and so are components that are added or removed.
 *
 * For a part of an instance of a prefab it names the prefab, marks what the entity changes of it, and gives single
 * properties and components the prefab's values again.
 */
EPrefabRequest DrawDetailsPanel(FEditorSession& Session,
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

/** The nav mesh as triangles to be shown over the scene (FRenderView::Overlay): a little above the ground it is on. */
std::vector<glm::vec3> MakeNavMeshOverlay(const INavigationSystem& Navigation);

/** Where something is put in the viewport. */
struct FPlacement
{
	FPlacementOffset Offset;
	/** The way out of the surface at Offset.World; up where there is none. */
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
};

/**
 * The scene as the editor camera sees it, rendered into a texture the size of the panel. Click to select what is under
 * the mouse (nothing clears the selection), with Ctrl to add it or take it out and with Shift to add it, or drag a box
 * around what is to be selected (FindEntitiesInBox). Drag the gizmo's handles to move, rotate or scale all that is
 * selected (W, E and R, or the toolbar, switch between them; hold Ctrl to snap): the gizmo is at the one selected last,
 * and the others follow it (FollowGizmo). End puts the selection on what is below it, and Delete deletes it. The camera
 * works as Unreal's: hold the right mouse button to look around and fly with W, A, S and D (Q and E go down and up, the
 * wheel changes the speed); drag with Alt and the left button to orbit, with Alt and the right to come closer or go
 * away, and with the middle button to pan; scroll to zoom. The selection and its children are outlined, and F frames
 * their meshes. Widgets are over the scene as in the game: the mouse drags those that are selected, and only those in
 * the world (EWidgetSpace) have the gizmo. While the scene plays, the keyboard belongs to the game when the viewport
 * has focus, unless the camera flies. Drop something from the Place Actors panel, or a prefab or model file from the
 * Content Browser, to place it on what the mouse points at (GetPlacement), or a material, to give it to a mesh.
 */
class FViewportPanel
{
public:
	/** TargetFormat is the format of the frame the UI is drawn into, so the scene's colours come out right on it. */
	explicit FViewportPanel(nvrhi::Format InTargetFormat) : TargetFormat(InTargetFormat) {}

	/**
	 * Assets, when given, is the project's: dropped files are relative to its root. Navigation, when given, is kept up
	 * to date with the scene while the nav mesh shows. While Sculptor, when given, is usable, the left button changes
	 * the ground (with Shift the other way round) rather than selecting, and [ and ] the size of its brush.
	 */
	void Draw(FEditorSession& Session,
			  FRenderer& Renderer,
			  FRenderDevice& Device,
			  FAssetManager* Assets = nullptr,
			  INavigationSystem* Navigation = nullptr,
			  FLandscapeSculptor* Sculptor = nullptr);

	/** The classes that Blueprints dropped on the scene are looked for in, which must live longer. */
	void SetClasses(const FClassRegistry* InClasses) { Classes = InClasses; }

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
	/** Lights scenes without a light of their own (FRenderView::bWorkLight), but not through their own camera. */
	void SetWorkLight(bool bLight) { bWorkLight = bLight; }
	/** True when the last frame drawn had a left click on the scene's image, not on the toolbar or a gizmo handle. */
	bool WasSceneClicked() const { return bSceneClicked; }

	/** True while the right mouse button flies the camera, which then has the keyboard. */
	bool IsFlying() const { return DragMode == EDragMode::Look; }

	/** The size of the scene's image in the last frame drawn, in pixels. */
	const glm::vec2& GetImageSize() const { return ImageSize; }
	/** Its top left in the window. */
	const glm::vec2& GetImageOrigin() const { return ImageOrigin; }

	/**
	 * Where something put at a pixel of the scene's image (from its top left) goes: in the world, on the surface that
	 * the editor camera sees there (FRenderer::Raycast), or without one on the ground (FEditorCamera::GetGroundPoint),
	 * and widgets that far from the middle of the screen.
	 */
	FPlacement GetPlacement(const FScene& Scene, const FRenderer& Renderer, const glm::vec2& Pixel) const;

	/**
	 * Places a document (PlaceDocumentAndLog, Source is what the log calls it) as one undo step. On a floor it stands
	 * where Place says; at a wall or a ceiling it is moved out until its meshes only touch it.
	 */
	void Place(FEditorSession& Session,
			   const FRenderer& Renderer,
			   const FJson& Document,
			   const FPlacement& Place,
			   const std::string& Source);

	/** Turns the camera to all that is selected in the world, as the F key does. */
	void FrameSelection(const FEditorSession& Session, const FRenderer& Renderer);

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

	/** True while the mouse drags the selected widgets: a gesture, whose changes are one undo step. */
	bool IsDraggingWidget() const { return DragMode == EDragMode::Widget; }

	/** True while the mouse changes the ground: a gesture too. */
	bool IsSculpting() const { return DragMode == EDragMode::Sculpt; }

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
		/** The left button on a widget: moving it and those selected with it. */
		Widget,
		/** The left button elsewhere: selecting what is in a box. */
		Box,
		/** The left button while the ground is to be changed. */
		Sculpt,
	};

	/** A widget that is dragged, and its FWidgetComponent::Position before. */
	struct FDraggedWidget
	{
		FEntity Entity;
		glm::vec2 Start{0.0f};
	};

	/** An entity that the gizmo moves, and its world matrix before. */
	struct FGizmoStart
	{
		FEntity Entity;
		glm::mat4 World{1.0f};
	};

	void
	AcceptDrops(FEditorSession& Session, const FRenderer& Renderer, FAssetManager* Assets, const glm::vec2& Origin);
	/** Gives the mesh at a pixel of the image a material, as one undo step. */
	void GiveMaterial(FEditorSession& Session,
					  const FRenderer& Renderer,
					  FAssetManager* Assets,
					  const std::string& Path,
					  const glm::vec2& Pixel) const;
	/** What the editor camera sees at a pixel of the image. */
	std::optional<FSurfaceHit>
	FindSurface(const FScene& Scene, const FRenderer& Renderer, const glm::vec2& Pixel) const;
	/** A ring where something dragged over the image would be placed. */
	void DrawPlacementMark(const FPlacement& Place) const;
	/** Draws lines in the world over the image. */
	void DrawLines(const std::vector<FWorldLine>& Lines, const FRenderView& View) const;
	/** Selects what the left button was pressed on, and begins to drag widgets or a box. */
	void ClickScene(FEditorSession& Session, FRenderer& Renderer, const FRenderView& View);
	void DragWidgets(FEditorSession& Session);
	/** Draws the box and selects what is in it. */
	void DragBox(FEditorSession& Session, const FRenderer& Renderer, const FRenderView& View);
	/** Changes the ground under the mouse while the left button is down, and draws the brush on it. */
	void Sculpt(FEditorSession& Session,
				FLandscapeSculptor& Sculptor,
				FAssetManager& Assets,
				const FRenderView& View,
				bool bHovered);
	/** The gizmo, which moves all that is selected in the world. */
	void MoveSelection(FEditorSession& Session, const FRenderView& View);
	/** Puts the nav mesh into View, or a message at the bottom of the image if there is none. */
	void ShowNavMesh(const FScene& Scene, INavigationSystem& Navigation, FRenderView& View);
	/**
	 * Puts an icon for each light and particle system into View, and lines over the image that show what the selected
	 * ones shine on or come from.
	 */
	void
	ShowEntityVisuals(const FScene& Scene, std::span<const FEntity> Selected, FRenderer& Renderer, FRenderView& View);

	nvrhi::Format TargetFormat;
	const FClassRegistry* Classes = nullptr;
	nvrhi::TextureHandle SceneTexture;
	glm::vec2 ImageOrigin{0.0f};
	glm::vec2 ImageSize{1.0f};
	FEditorCamera Camera;
	FTransformGizmo Gizmo;
	EDragMode DragMode = EDragMode::None;
	std::vector<FDraggedWidget> DraggedWidgets;
	/** The widget under the mouse is to be selected alone when the button comes up without a drag. */
	bool bSelectOnRelease = false;
	/** Where the box began, in pixels of the image, and what was selected and stays so. */
	glm::vec2 BoxStart{0.0f};
	std::vector<FEntity> SelectedBeforeBox;
	/** Empty while no handle is dragged; else the entity at the gizmo first. */
	std::vector<FGizmoStart> GizmoStart;
	bool bSceneCamera = false;
	bool bShowWidgets = true;
	bool bShowNavMesh = false;
	/** The nav mesh as it is shown, and which one it is (INavigationSystem::GetBuildCount). */
	std::vector<glm::vec3> NavMeshOverlay;
	std::optional<uint64> NavMeshBuild;
	/** By EEntityIcon; made in the first frame. */
	std::array<FTextureId, NumEntityIcons> IconTextures{
		InvalidTextureId, InvalidTextureId, InvalidTextureId, InvalidTextureId, InvalidTextureId, InvalidTextureId};
	bool bFocused = false;
	bool bFocusRequested = false;
	bool bGameHasKeys = false;
	bool bWorkLight = false;
	bool bSceneClicked = false;
};
