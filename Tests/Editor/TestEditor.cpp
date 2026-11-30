#include "../Graphics/GraphicsTestUtils.h"

#include "Core/Components.h"
#include "Editor/Editor.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <fstream>
#include <vector>

namespace
{
constexpr uint32 Width = 800;
constexpr uint32 Height = 450;

/** A test device, an offscreen target and an editor on a project folder holding one scene. */
struct FEditorFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FEditor> Editor;
	nvrhi::TextureHandle Target;
	std::filesystem::path Project = std::filesystem::temp_directory_path() / "pp_editor_project";

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		std::filesystem::remove_all(Project);
		std::filesystem::create_directories(Project);
		std::ofstream(Project / "Level.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
				{ "Id": 0, "Name": "Sun", "Components": { "DirectionalLight": {} } },
				{ "Id": 1, "Name": "Box", "Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";

		FEditorDesc Desc;
		Desc.ProjectRoot = Project;
		Desc.TargetFormat = nvrhi::Format::RGBA8_UNORM;
		Editor = FEditor::Create(*Device, nullptr, Desc);
		REQUIRE(Editor != nullptr);
		Target = Device->CreateRenderTarget(Width, Height, Desc.TargetFormat, "EditorTest");
		REQUIRE(Target);
		return true;
	}

	~FEditorFixture()
	{
		Editor.reset();
		std::error_code Error;
		std::filesystem::remove_all(Project, Error);
	}

	FEditorFixture() = default;
	FEditorFixture(const FEditorFixture&) = delete;
	FEditorFixture& operator=(const FEditorFixture&) = delete;

	void Frames(int32 Count)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			Editor->Frame(1.0 / 60.0, Target);
			Device->EndOffscreenFrame();
		}
	}

	// Input, one event per frame (ImGui applies one button change per frame).

	void MoveMouse(const glm::vec2& Position)
	{
		ImGui::GetIO().AddMousePosEvent(Position.x, Position.y);
		Frames(1);
	}

	void SetButton(ImGuiMouseButton Button, bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(Button, bDown);
		Frames(1);
	}

	void Click(const glm::vec2& Position)
	{
		MoveMouse(Position);
		SetButton(ImGuiMouseButton_Left, true);
		SetButton(ImGuiMouseButton_Left, false);
	}

	void Drag(ImGuiMouseButton Button, const glm::vec2& From, const glm::vec2& To)
	{
		MoveMouse(From);
		SetButton(Button, true);
		MoveMouse((From + To) * 0.5f);
		MoveMouse(To);
		SetButton(Button, false);
	}

	void PressKey(ImGuiKey Key)
	{
		ImGui::GetIO().AddKeyEvent(Key, true);
		Frames(1);
		ImGui::GetIO().AddKeyEvent(Key, false);
		Frames(1);
	}

	/**
	 * Presses Key with the shortcut modifier held: Ctrl, or Cmd on macOS, where ImGui swaps the two so that Ctrl
	 * shortcuts (ImGuiMod_Ctrl) answer to Cmd.
	 */
	void PressCtrlShortcut(ImGuiKey Key)
	{
		const ImGuiKey Modifier = ImGui::GetIO().ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
		ImGui::GetIO().AddKeyEvent(Modifier, true);
		Frames(1);
		PressKey(Key);
		ImGui::GetIO().AddKeyEvent(Modifier, false);
		Frames(1);
	}

	/** The screen rectangle the viewport shows the scene in. */
	ImRect GetViewportRect() const
	{
		const ImGuiWindow* Viewport = ImGui::FindWindowByName(ViewportPanelName);
		REQUIRE(Viewport != nullptr);
		return Viewport->ContentRegionRect;
	}

	glm::vec2 GetViewportCenter() const
	{
		const ImRect Rect = GetViewportRect();
		return glm::vec2(Rect.GetCenter().x, Rect.GetCenter().y);
	}

	/** Where a world point appears on screen in the viewport. */
	glm::vec2 ToScreen(const glm::vec3& Point)
	{
		const ImRect Rect = GetViewportRect();
		const FRenderView View = Editor->GetViewport().GetCamera().GetView();
		const glm::vec4 Clip = View.Camera.GetProjectionMatrix(Rect.GetWidth() / Rect.GetHeight()) *
							   glm::inverse(View.CameraToWorld) * glm::vec4(Point, 1.0f);
		const glm::vec2 Ndc = glm::vec2(Clip) / Clip.w;
		return glm::vec2(Rect.Min.x + (0.5f + 0.5f * Ndc.x) * Rect.GetWidth(),
						 Rect.Min.y + (0.5f - 0.5f * Ndc.y) * Rect.GetHeight());
	}

	FEntity Find(const char* Name) const { return Editor->GetSession().GetScene().FindEntityByName(Name); }
};

#define REQUIRE_EDITOR_FIXTURE(Name)                                                                                   \
	FEditorFixture Name;                                                                                               \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
} // namespace

TEST_CASE("The editor draws its docked panels with the scene in the viewport, without validation errors")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	CHECK(Fixture.Editor->GetSession().GetScene().GetRegistry().Num() == 2);
	// A clear colour no panel uses, so the viewport's pixels are recognisable.
	Fixture.Editor->GetViewport().GetCamera().Lens.ClearColor = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
	Fixture.Frames(3);

	// The viewport panel is docked in the middle and its scene texture fills it.
	const ImGuiWindow* Viewport = ImGui::FindWindowByName(ViewportPanelName);
	REQUIRE(Viewport != nullptr);
	CHECK(Viewport->DockIsActive);
	nvrhi::ITexture* SceneTexture = Fixture.Editor->GetViewport().GetSceneTexture();
	REQUIRE(SceneTexture != nullptr);
	CHECK(SceneTexture->getDesc().width == static_cast<uint32>(Viewport->ContentRegionRect.GetWidth()));
	CHECK(SceneTexture->getDesc().height == static_cast<uint32>(Viewport->ContentRegionRect.GetHeight()));
	CHECK(Viewport->Pos.x > 0.0f);
	CHECK(Viewport->Pos.x + Viewport->Size.x < static_cast<float>(Width));
	for (const char* Panel : {HierarchyPanelName, InspectorPanelName, ContentPanelName, LogPanelName})
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(Panel);
		REQUIRE(Window != nullptr);
		CHECK(Window->DockIsActive);
	}

	// The frame shows the scene texture where the viewport is: its top left corner is the clear colour.
	std::vector<uint8> Scene;
	REQUIRE(Fixture.Device->ReadbackTexture(SceneTexture, Scene));
	std::vector<uint8> Frame;
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Frame));
	const FPixel SceneCorner = GetPixel(Scene, SceneTexture->getDesc().width, 2, 2);
	CHECK(SceneCorner.R > 200);
	CHECK(SceneCorner.G < 40);
	const FPixel FrameCorner = GetPixel(Frame,
										Width,
										static_cast<uint32>(Viewport->ContentRegionRect.Min.x) + 2,
										static_cast<uint32>(Viewport->ContentRegionRect.Min.y) + 2);
	CHECK(PixelNear(FrameCorner, SceneCorner.R, SceneCorner.G, SceneCorner.B));
	// Outside the viewport the panels are drawn, not the scene.
	CHECK_FALSE(PixelNear(GetPixel(Frame, Width, 4, Height - 4), SceneCorner.R, SceneCorner.G, SceneCorner.B));

	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Quitting and opening ask first while there are unsaved changes")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(1);
	FEditorSession& Session = Fixture.Editor->GetSession();
	Session.CreateEntity("Unsaved");
	REQUIRE(Session.IsModified());

	Fixture.Editor->RequestQuit();
	Fixture.Frames(2);
	CHECK_FALSE(Fixture.Editor->WantsToQuit());
	CHECK(ImGui::GetTopMostPopupModal() != nullptr);

	// Opening from the editor (not the session) is direct; it is the menu and the content browser that ask.
	CHECK(Fixture.Editor->OpenScene("Level.scene.json"));
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	CHECK_FALSE(Session.IsModified());

	Fixture.Frames(1);
	Fixture.Editor->RequestQuit();
	CHECK(Fixture.Editor->WantsToQuit());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The editor collects log messages while it exists, and a scene that fails to open is reported")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorLog& Log = Fixture.Editor->GetLog();
	const size_t Before = Log.GetNumLines();
	PP_LOG(EditorTest, Log, "Hello from a test");
	CHECK(Log.GetNumLines() == Before + 1);

	const FEntity Entity = Fixture.Editor->GetSession().CreateEntity("Keep");
	CHECK_FALSE(Fixture.Editor->OpenScene("Missing.scene.json"));
	CHECK(Fixture.Editor->GetSession().GetScene().GetRegistry().IsValid(Entity));
	bool bReported = false;
	Log.ForEach(
		[&bReported](const FEditorLogLine& Line)
		{
			bReported |=
				Line.Verbosity == ELogVerbosity::Error && Line.Message.find("Missing.scene.json") != std::string::npos;
		});
	CHECK(bReported);

	Fixture.Frames(2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Prefab files and asset paths resolve against the editor's project")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FAssetManager& Assets = Fixture.Editor->GetAssets();
	CHECK(Assets.GetProjectRoot() == Fixture.Project);
	CHECK(Assets.Find(EAssetType::Mesh, "builtin:Cube") != InvalidAssetId);
	CHECK(Fixture.Editor->GetContentBrowser().GetEntries().size() == 1);
	CHECK(Fixture.Editor->GetTypes().FindComponentType("Transform") != nullptr);
}

TEST_CASE("Clicking the viewport selects the entity under the mouse, and empty space clears the selection")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	Fixture.Editor->GetViewport().GetCamera().Frame(glm::vec3(0.0f), 1.0f);
	Fixture.Frames(3);
	const FEntity Box = Fixture.Find("Box");
	REQUIRE_FALSE(Box.IsNull());
	FEditorSession& Session = Fixture.Editor->GetSession();
	CHECK(Session.GetSelection().IsNull());

	Fixture.Click(Fixture.ToScreen(glm::vec3(0.0f)));
	CHECK(Session.GetSelection() == Box);

	const ImRect Rect = Fixture.GetViewportRect();
	Fixture.Click(glm::vec2(Rect.Max.x - 10.0f, Rect.Max.y - 10.0f));
	CHECK(Session.GetSelection().IsNull());
	// Selecting is not an edit.
	CHECK_FALSE(Session.IsModified());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Dragging the gizmo in the viewport moves the selected entity")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	Fixture.Editor->GetViewport().GetCamera().Frame(glm::vec3(0.0f), 1.0f);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Box = Fixture.Find("Box");
	Session.Select(Box);
	Fixture.Frames(3);
	CHECK(Fixture.Editor->GetViewport().GetGizmo().Operation == EGizmoOperation::Translate);

	// Find the X arrow by walking out from the box's centre along the screen direction of world +X.
	const glm::vec2 Origin = Fixture.ToScreen(glm::vec3(0.0f));
	const glm::vec2 Direction = glm::normalize(Fixture.ToScreen(glm::vec3(1.0f, 0.0f, 0.0f)) - Origin);
	// The first run of hovered positions is the arrow; it ends where the mouse leaves it.
	std::vector<float> Run;
	for (float Distance = 12.0f; Distance <= 200.0f; Distance += 3.0f)
	{
		Fixture.MoveMouse(Origin + Direction * Distance);
		if (Fixture.Editor->GetViewport().GetGizmo().IsHovered())
		{
			Run.push_back(Distance);
		}
		else if (!Run.empty())
		{
			break;
		}
	}
	REQUIRE_FALSE(Run.empty());

	const glm::vec2 Start = Origin + Direction * Run[Run.size() / 2];
	Fixture.Drag(ImGuiMouseButton_Left, Start, Start + Direction * 50.0f);
	const FTransformComponent& Transform = Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Box);
	CHECK(Transform.Position.x > 0.05f);
	CHECK(std::abs(Transform.Position.y) < 1e-3f);
	CHECK(std::abs(Transform.Position.z) < 1e-3f);
	CHECK(Session.IsModified());
	// The press went to the gizmo: it did not pick (and so did not clear the selection), and the panel stayed docked.
	CHECK(Session.GetSelection() == Box);
	const ImGuiWindow* Viewport = ImGui::FindWindowByName(ViewportPanelName);
	REQUIRE(Viewport != nullptr);
	CHECK(Viewport->DockIsActive);

	// The whole drag became one undo step when the button was released. Ctrl+Z takes it back, Ctrl+Y redoes it.
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK(Session.GetUndoDescription() == "Transform");
	const glm::vec3 Moved = Transform.Position;
	Fixture.PressCtrlShortcut(ImGuiKey_Z);
	const FEntity Restored = Fixture.Find("Box");
	CHECK(Session.GetSelection() == Restored);
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Restored).Position == glm::vec3(0.0f));
	CHECK_FALSE(Session.IsModified());
	Fixture.PressCtrlShortcut(ImGuiKey_Y);
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Fixture.Find("Box")).Position == Moved);
	CHECK_FALSE(Session.CanRedo());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Copy, cut, paste, duplicate and delete work on the selection from the keyboard")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	FEditorSession& Session = Fixture.Editor->GetSession();
	Session.Select(Fixture.Find("Box"));
	Fixture.Frames(2);

	// The clipboard of a UI without a window lives in memory, so this never touches the system clipboard.
	Fixture.PressCtrlShortcut(ImGuiKey_C);
	const char* Clipboard = ImGui::GetClipboardText();
	REQUIRE(Clipboard != nullptr);
	CHECK(std::string(Clipboard).find("\"Box\"") != std::string::npos);

	Fixture.PressCtrlShortcut(ImGuiKey_V);
	CHECK(Session.GetScene().GetRegistry().Num() == 3);
	CHECK(Session.GetSelection() != Fixture.Find("Box"));
	CHECK(Session.GetScene().GetRegistry().GetComponent<FNameComponent>(Session.GetSelection()).Name == "Box");
	CHECK(Session.GetUndoDescription() == "Paste");

	Fixture.PressCtrlShortcut(ImGuiKey_D);
	CHECK(Session.GetScene().GetRegistry().Num() == 4);
	CHECK(Session.GetUndoDescription() == "Duplicate");

	Fixture.PressCtrlShortcut(ImGuiKey_X);
	CHECK(Session.GetScene().GetRegistry().Num() == 3);
	CHECK(Session.GetSelection().IsNull());
	Fixture.PressCtrlShortcut(ImGuiKey_V);
	CHECK(Session.GetScene().GetRegistry().Num() == 4);

	// Delete, with the mouse over the viewport.
	const ImRect Rect = Fixture.GetViewportRect();
	Fixture.MoveMouse(glm::vec2(Rect.Max.x - 10.0f, Rect.Max.y - 10.0f));
	Fixture.PressKey(ImGuiKey_Delete);
	CHECK(Session.GetScene().GetRegistry().Num() == 3);
	CHECK(Session.GetUndoDescription() == "Delete");
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The viewport outlines the selection and frames its meshes with F")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Box = Fixture.Find("Box");
	FTransformComponent& Transform = Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Box);
	Transform.Position = glm::vec3(3.0f, 1.0f, 0.0f);
	Transform.Scale = glm::vec3(2.0f);
	Fixture.Editor->GetViewport().GetCamera().Frame(glm::vec3(3.0f, 1.0f, 0.0f), 3.0f);

	// The default outline colour (1, 0.6, 0.1) appears in the scene image only while the box is selected.
	const auto CountOutlinePixels = [&Fixture]
	{
		std::vector<uint8> Pixels;
		nvrhi::ITexture* Scene = Fixture.Editor->GetViewport().GetSceneTexture();
		REQUIRE(Fixture.Device->ReadbackTexture(Scene, Pixels));
		size_t Count = 0;
		for (size_t Offset = 0; Offset + 3 < Pixels.size(); Offset += 4)
		{
			Count += std::abs(Pixels[Offset] - 255) <= 2 && std::abs(Pixels[Offset + 1] - 153) <= 2 &&
							 std::abs(Pixels[Offset + 2] - 26) <= 2
						 ? 1
						 : 0;
		}
		return Count;
	};
	Fixture.Frames(3);
	CHECK(CountOutlinePixels() == 0);
	Session.Select(Box);
	Fixture.Frames(2);
	CHECK(CountOutlinePixels() > 50);

	// F, with the mouse over the viewport: centred on the box, far enough to see its 2 m cube whole.
	Fixture.MoveMouse(Fixture.GetViewportCenter());
	Fixture.PressKey(ImGuiKey_F);
	const FEditorCamera& Camera = Fixture.Editor->GetViewport().GetCamera();
	CHECK(glm::length(Camera.GetTarget() - glm::vec3(3.0f, 1.0f, 0.0f)) < 1e-4f);
	CHECK(Camera.GetDistance() == doctest::Approx(std::sqrt(3.0f) / std::sin(glm::radians(30.0f)) * 1.1f));

	// An entity without meshes is framed a metre around its position.
	Session.Select(Fixture.Find("Sun"));
	Fixture.PressKey(ImGuiKey_F);
	CHECK(glm::length(Camera.GetTarget()) < 1e-4f);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The viewport orbits, pans and zooms with the mouse, and switches gizmo modes with W, E and R")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(3);
	FEditorCamera& Camera = Fixture.Editor->GetViewport().GetCamera();
	const glm::vec2 Center = Fixture.GetViewportCenter();

	const float Yaw = Camera.GetYaw();
	Fixture.Drag(ImGuiMouseButton_Right, Center, Center + glm::vec2(60.0f, 0.0f));
	CHECK(Camera.GetYaw() != doctest::Approx(Yaw));

	// Alt and the left button orbit too, without picking.
	const float Pitch = Camera.GetPitch();
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
	Fixture.Drag(ImGuiMouseButton_Left, Center, Center + glm::vec2(0.0f, 40.0f));
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
	Fixture.Frames(1);
	CHECK(Camera.GetPitch() != doctest::Approx(Pitch));

	const glm::vec3 Target = Camera.GetTarget();
	Fixture.Drag(ImGuiMouseButton_Middle, Center, Center + glm::vec2(30.0f, 30.0f));
	CHECK(glm::length(Camera.GetTarget() - Target) > 0.01f);

	const float Distance = Camera.GetDistance();
	Fixture.MoveMouse(Center);
	ImGui::GetIO().AddMouseWheelEvent(0.0f, 1.0f);
	Fixture.Frames(1);
	CHECK(Camera.GetDistance() < Distance);

	FTransformGizmo& Gizmo = Fixture.Editor->GetViewport().GetGizmo();
	Fixture.PressKey(ImGuiKey_E);
	CHECK(Gizmo.Operation == EGizmoOperation::Rotate);
	Fixture.PressKey(ImGuiKey_R);
	CHECK(Gizmo.Operation == EGizmoOperation::Scale);
	Fixture.PressKey(ImGuiKey_W);
	CHECK(Gizmo.Operation == EGizmoOperation::Translate);

	// A camera drag that leaves the panel keeps going until the button is released, and then stops.
	const float YawBefore = Camera.GetYaw();
	Fixture.MoveMouse(Center);
	Fixture.SetButton(ImGuiMouseButton_Right, true);
	Fixture.MoveMouse(glm::vec2(2.0f, 2.0f));
	Fixture.SetButton(ImGuiMouseButton_Right, false);
	const float YawAfter = Camera.GetYaw();
	CHECK(YawAfter != doctest::Approx(YawBefore));
	Fixture.MoveMouse(Center);
	CHECK(Camera.GetYaw() == doctest::Approx(YawAfter));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
