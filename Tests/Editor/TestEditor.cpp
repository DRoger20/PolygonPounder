#include "../Graphics/GraphicsTestUtils.h"

#include "Core/Components.h"
#include "Core/Json.h"
#include "Core/LevelLoader.h"
#include "Core/LevelStreaming.h"
#include "Core/Project.h"
#include "Core/WidgetLayout.h"
#include "Editor/Editor.h"

#include "../TestChildProcess.h"
#include "FakeEditorScripting.h"
#include "FakeNavigation.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <utility>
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
	/** Set before Init to give the editor play systems. */
	FPlaySystemsFactory PlaySystems;
	/** Set before Init to give the editor a stand-in for navigation, which Navigation then is. */
	bool bFakeNavigation = false;
	FFakeNavigation* Navigation = nullptr;
	/** Set before Init to hear when the project's settings changed. */
	std::function<void(const FProject&)> ProjectChanged;
	/** Set before Init to let the editor compile materials: PP_SHADER_COMPILER. */
	std::string ShaderCompiler;
	/** Set before Init to give the editor a stand-in Player app (a small file: exports copy it, nothing runs it). */
	bool bFakePlayer = false;
	std::filesystem::path PlayerFolder = std::filesystem::temp_directory_path() / "pp_editor_player";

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
		Desc.PlaySystems = PlaySystems;
		Desc.ProjectChanged = ProjectChanged;
		Desc.GameBuild.ShaderCompiler = ShaderCompiler;
		if (bFakeNavigation)
		{
			Desc.Navigation = [this](const FRenderer&)
			{
				auto Made = std::make_unique<FFakeNavigation>();
				Navigation = Made.get();
				return Made;
			};
		}
		if (bFakePlayer)
		{
			std::filesystem::create_directories(PlayerFolder);
			std::ofstream(PlayerFolder / "Player.exe") << "player";
			Desc.PlayerExecutable = PlayerFolder / "Player.exe";
		}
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
		std::filesystem::remove_all(PlayerFolder, Error);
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

	/** Where something put at a pixel of the viewport's image would go now. */
	FPlacement GetPlacement(const glm::vec2& Pixel) const
	{
		return Editor->GetViewport().GetPlacement(Editor->GetSession().GetScene(), Editor->GetRenderer(), Pixel);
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

	/**
	 * Where a button of the main toolbar is (Id as in Editor.h), found by moving the mouse along the toolbar until it
	 * hovers the button. The play buttons are in the middle third.
	 */
	std::optional<glm::vec2> FindToolbarButton(const char* Id)
	{
		const ImGuiWindow* Toolbar = ImGui::FindWindowByName(MainToolbarName);
		REQUIRE(Toolbar != nullptr);
		const ImGuiID Button = ImHashStr(Id, 0, Toolbar->ID);
		const float Y = Toolbar->Pos.y + Toolbar->Size.y * 0.5f;
		for (float X = Toolbar->Pos.x + Toolbar->Size.x / 3.0f; X < Toolbar->Pos.x + Toolbar->Size.x * 2.0f / 3.0f;
			 X += 5.0f)
		{
			MoveMouse(glm::vec2(X, Y));
			// This frame's: ImGui::GetHoveredID() would also answer with the last frame's.
			if (ImGui::GetCurrentContext()->HoveredId == Button)
			{
				return glm::vec2(X, Y);
			}
		}
		return std::nullopt;
	}

	/**
	 * Where an item of a panel is, found by moving the mouse down a column of the panel, at X, until it hovers the
	 * item.
	 */
	std::optional<glm::vec2> FindItem(const char* WindowName, ImGuiID Id, float X)
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(WindowName);
		REQUIRE(Window != nullptr);
		for (float Y = Window->Pos.y; Y < Window->Pos.y + Window->Size.y; Y += 4.0f)
		{
			MoveMouse(glm::vec2(X, Y));
			if (ImGui::GetCurrentContext()->HoveredId == Id)
			{
				return glm::vec2(X, Y);
			}
		}
		return std::nullopt;
	}

	/** Where the tile of a project file is in the Content Browser, found by moving the mouse over the panel. */
	std::optional<glm::vec2> FindTile(const char* Path)
	{
		const ImGuiWindow* Browser = ImGui::FindWindowByName(ContentBrowserPanelName);
		REQUIRE(Browser != nullptr);
		REQUIRE(Browser->DC.ChildWindows.Size == 1);
		const ImGuiWindow* Files = Browser->DC.ChildWindows[0];
		const ImGuiID Tile = ImHashStr("##Tile", 0, ImHashStr(Path, 0, Files->ID));
		for (float X = Files->Pos.x + 30.0f; X < Files->Pos.x + Files->Size.x; X += 40.0f)
		{
			const std::optional<glm::vec2> Place = FindItem(Files->Name, Tile, X);
			if (Place)
			{
				return Place;
			}
		}
		return std::nullopt;
	}

	/** Drags with the left button from an item to a point, over a few frames, and lets go. */
	void DragAndDrop(const glm::vec2& From, const glm::vec2& To)
	{
		MoveMouse(From);
		SetButton(ImGuiMouseButton_Left, true);
		MoveMouse(From + glm::vec2(20.0f, 0.0f));
		MoveMouse(To + glm::vec2(1.0f, 1.0f));
		MoveMouse(To);
		SetButton(ImGuiMouseButton_Left, false);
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

TEST_CASE("The editor draws Unreal's layout with the scene in the viewport, without validation errors")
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
	for (const char* Panel :
		 {OutlinerPanelName, DetailsPanelName, ContentBrowserPanelName, OutputLogPanelName, PlaceActorsPanelName})
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(Panel);
		REQUIRE(Window != nullptr);
		CHECK(Window->DockIsActive);
	}
	// The toolbar runs along the top, below the menus; Place Actors is left of the viewport, the Outliner top right
	// with the Details below it, and the Content Browser and the log are along the bottom, with the browser in front.
	const ImGuiWindow* Toolbar = ImGui::FindWindowByName(MainToolbarName);
	REQUIRE(Toolbar != nullptr);
	CHECK(Toolbar->Pos.y > 0.0f);
	CHECK(Toolbar->Pos.y + Toolbar->Size.y <= Viewport->Pos.y);
	CHECK(Toolbar->Size.x == static_cast<float>(Width));
	const ImGuiWindow* Outliner = ImGui::FindWindowByName(OutlinerPanelName);
	const ImGuiWindow* Details = ImGui::FindWindowByName(DetailsPanelName);
	CHECK(Outliner->Pos.x >= Viewport->Pos.x + Viewport->Size.x);
	CHECK(Outliner->Pos.x + Outliner->Size.x == static_cast<float>(Width));
	CHECK(Outliner->Pos.y == Viewport->Pos.y);
	CHECK(Details->Pos.x == Outliner->Pos.x);
	CHECK(Details->Pos.y >= Outliner->Pos.y + Outliner->Size.y);
	const ImGuiWindow* ContentBrowser = ImGui::FindWindowByName(ContentBrowserPanelName);
	CHECK(ContentBrowser->Pos.y >= Viewport->Pos.y + Viewport->Size.y);
	CHECK(ContentBrowser->Pos.x + ContentBrowser->Size.x <= Outliner->Pos.x);
	const ImGuiWindow* PlaceActors = ImGui::FindWindowByName(PlaceActorsPanelName);
	CHECK(PlaceActors->Pos.x == 0.0f);
	CHECK(PlaceActors->Pos.x + PlaceActors->Size.x <= Viewport->Pos.x);
	CHECK(PlaceActors->Pos.y == Viewport->Pos.y);
	CHECK(ContentBrowser->Pos.x == 0.0f);
	CHECK(ContentBrowser->DockTabIsVisible);
	CHECK_FALSE(static_cast<bool>(ImGui::FindWindowByName(OutputLogPanelName)->DockTabIsVisible));
	CHECK(ImGui::FindWindowByName(OutputLogPanelName)->DockNode == ContentBrowser->DockNode);
	// The editor's font is Roboto, and its panels a dark grey.
	CHECK(std::string(ImGui::GetFont()->GetDebugName()) == "Roboto Medium");
	const ImVec4 Panel = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
	CHECK(Panel.x == Panel.z);
	CHECK(Panel.x < 0.2f);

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

TEST_CASE("Edit > Project Settings... opens the project's settings, and who uses them hears of changes")
{
	FEditorFixture Fixture;
	std::vector<FProject> Changes;
	Fixture.ProjectChanged = [&Changes](const FProject& Project) { Changes.push_back(Project); };
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	Fixture.Frames(2);
	const FProjectSettingsPanel& Panel = Fixture.Editor->GetProjectSettings();
	CHECK_FALSE(Panel.IsOpen());
	const ImGuiWindow* MenuBar = ImGui::FindWindowByName("##MainMenuBar");
	REQUIRE(MenuBar != nullptr);
	const ImGuiContext& Context = *ImGui::GetCurrentContext();
	ImGui::ActivateItemByID(ImHashStr("Edit", 0, ImHashStr("##MenuBar", 0, MenuBar->ID)));
	Fixture.Frames(3);
	REQUIRE(Context.OpenPopupStack.Size == 1);
	ImGui::ActivateItemByID(ImHashStr("Project Settings...", 0, Context.OpenPopupStack[0].Window->ID));
	Fixture.Frames(3);
	CHECK(Panel.IsOpen());
	const ImGuiWindow* Window = ImGui::FindWindowByName(ProjectSettingsPanelName);
	REQUIRE(Window != nullptr);
	CHECK(Window->Active);
	CHECK(Context.NavWindow != nullptr);
	CHECK(Context.NavWindow->RootWindow == Window);
	CHECK(Changes.empty());

	// Changed in the window, which writes the file that the project did not have. The scene is no part of it.
	Fixture.Editor->GetProjectSettings().ShowPage(EProjectSettingsPage::Window);
	Fixture.Frames(2);
	const ImGuiWindow* Page = nullptr;
	for (const ImGuiWindow* Candidate : Context.Windows)
	{
		if (std::string(Candidate->Name).starts_with(std::string(ProjectSettingsPanelName) + "/##Page_"))
		{
			Page = Candidate;
		}
	}
	REQUIRE(Page != nullptr);
	ImGuiID Fullscreen = Page->ID;
	for (const char* Name : {"Window", "##Settings", "Fullscreen", "##Value"})
	{
		Fullscreen = ImHashStr(Name, 0, Fullscreen);
	}
	ImGui::ActivateItemByID(Fullscreen);
	Fixture.Frames(3);
	REQUIRE(Changes.size() == 1);
	CHECK(Changes[0].Window.bFullscreen);
	CHECK(LoadProjectFile(Fixture.Project / FProject::FileName).Project == Changes[0]);
	CHECK_FALSE(Fixture.Editor->GetSession().IsModified());
	CHECK_FALSE(Fixture.Editor->GetSession().CanUndo());

	// Ctrl+Z is the settings' while the window has the keyboard.
	Fixture.PressCtrlShortcut(ImGuiKey_Z);
	REQUIRE(Changes.size() == 2);
	CHECK_FALSE(Changes[1].Window.bFullscreen);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A prefab is opened from an instance of it, and the way back leads to the scene with the changed prefab")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	FEditorSession& Session = Editor.GetSession();
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	const auto Find = [&Session](const std::string& Name)
	{
		for (const FEntity Entity : Session.GetScene().GetRoots())
		{
			if (Session.GetScene().GetRegistry().GetComponent<FNameComponent>(Entity).Name == Name)
			{
				return Entity;
			}
		}
		return NullEntity;
	};
	// Nothing to open, and nowhere to go back to.
	Session.Select(Find("Box"));
	Editor.OpenPrefab();
	Editor.GoBack();
	CHECK_FALSE(Editor.CanGoBack());
	CHECK(Session.GetScenePath().filename() == "Level.scene.json");

	std::string Error;
	const std::filesystem::path File = Fixture.Project / "Prefabs" / "Box.prefab.json";
	REQUIRE(Session.SavePrefab(Find("Box"), File, Error));
	REQUIRE(Session.SaveScene());
	Editor.GetViewport().GetCamera().Frame(glm::vec3(3.0f, 2.0f, 1.0f), 4.0f);
	const glm::mat4 Camera = Editor.GetViewport().GetCamera().GetView().CameraToWorld;
	Session.Select(Find("Box"));
	Editor.OpenPrefab();
	REQUIRE(Session.GetScenePath().filename() == "Box.prefab.json");
	CHECK(Editor.CanGoBack());
	CHECK(Session.GetSelection() == Session.GetScene().GetRoots().front());
	CHECK(Editor.GetViewport().GetCamera().GetView().CameraToWorld != Camera);
	Fixture.Frames(2);

	Session.GetScene().GetRegistry().GetComponent<FMeshRendererComponent>(Session.GetSelection()).Roughness = 0.125f;
	Session.MarkModified("Edit MeshRenderer");
	REQUIRE(Session.SaveScene());
	const ImGuiWindow* Toolbar = ImGui::FindWindowByName(MainToolbarName);
	REQUIRE(Toolbar != nullptr);
	ImGui::ActivateItemByID(ImHashStr(ToolbarBackId, 0, Toolbar->ID));
	Fixture.Frames(3);
	REQUIRE(Session.GetScenePath().filename() == "Level.scene.json");
	CHECK_FALSE(Editor.CanGoBack());
	CHECK(Editor.GetViewport().GetCamera().GetView().CameraToWorld == Camera);
	CHECK(Session.GetScene().GetRegistry().GetComponent<FMeshRendererComponent>(Find("Box")).Roughness == 0.125f);
	CHECK_FALSE(Session.IsModified());

	// Other programs change prefabs too, which the scene shows soon after.
	std::optional<FJson> Document = LoadJsonFile(File);
	REQUIRE(Document.has_value());
	(*Document)["Entities"][0]["Components"]["MeshRenderer"]["Roughness"] = 0.75f;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File);
	REQUIRE(SaveJsonFile(File, *Document));
	std::filesystem::last_write_time(File, Time + std::chrono::seconds(2));
	Editor.Frame(FEditor::PrefabWatchSeconds, Fixture.Target);
	Fixture.Device->EndOffscreenFrame();
	CHECK(Session.GetScene().GetRegistry().GetComponent<FMeshRendererComponent>(Find("Box")).Roughness == 0.75f);

	// Another scene is not where the prefab was opened from.
	Session.Select(Find("Box"));
	Editor.OpenPrefab();
	REQUIRE(Editor.CanGoBack());
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	CHECK_FALSE(Editor.CanGoBack());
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

namespace
{
/** Three boxes of a metre next to each other along X, seen from the front. */
struct FBoxesFixture : FEditorFixture
{
	std::vector<FEntity> Boxes;

	bool Init()
	{
		if (!FEditorFixture::Init())
		{
			return false;
		}
		std::ofstream(Project / "Boxes.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
				{ "Id": 0, "Name": "Left", "Components": { "Transform": { "Position": [-2, 2, 0] },
					"MeshRenderer": { "Mesh": "builtin:Cube" } } },
				{ "Id": 1, "Name": "Middle", "Components": { "Transform": { "Position": [0, 2, 0] },
					"MeshRenderer": { "Mesh": "builtin:Cube" } } },
				{ "Id": 2, "Name": "Right", "Components": { "Transform": { "Position": [2, 2, 0] },
					"MeshRenderer": { "Mesh": "builtin:Cube" } } },
				{ "Id": 3, "Name": "Floor", "Components": { "Transform": { "Position": [0, -0.5, 0], "Scale": [30, 1, 30] },
					"MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
		REQUIRE(Editor->OpenScene("Boxes.scene.json"));
		FEditorCamera& Camera = Editor->GetViewport().GetCamera();
		Camera.Orbit(-Camera.GetYaw(), -0.3f - Camera.GetPitch());
		Camera.Frame(glm::vec3(0.0f, 2.0f, 0.0f), 3.0f);
		Frames(3);
		Boxes = {Find("Left"), Find("Middle"), Find("Right")};
		return true;
	}

	glm::vec3 GetPosition(FEntity Entity) const
	{
		return Editor->GetSession().GetScene().GetRegistry().GetComponent<FTransformComponent>(Entity).Position;
	}

	/** Holds a key, which on macOS is Cmd for Ctrl (PressCtrlShortcut). */
	void HoldKey(ImGuiKey Key, bool bDown)
	{
		const bool bSwap = Key == ImGuiMod_Ctrl && ImGui::GetIO().ConfigMacOSXBehaviors;
		ImGui::GetIO().AddKeyEvent(bSwap ? ImGuiMod_Super : Key, bDown);
		Frames(1);
	}

	/** Where the gizmo's arrow along world X, from an entity at Position, can be dragged. */
	glm::vec2 FindArrow(const glm::vec3& Position)
	{
		const glm::vec2 Origin = ToScreen(Position);
		const glm::vec2 Direction = glm::normalize(ToScreen(Position + glm::vec3(1.0f, 0.0f, 0.0f)) - Origin);
		std::vector<glm::vec2> Run;
		for (float Distance = 12.0f; Distance <= 200.0f; Distance += 3.0f)
		{
			MoveMouse(Origin + Direction * Distance);
			if (Editor->GetViewport().GetGizmo().IsHovered())
			{
				Run.push_back(Origin + Direction * Distance);
			}
			else if (!Run.empty())
			{
				break;
			}
		}
		REQUIRE_FALSE(Run.empty());
		return Run[Run.size() / 2];
	}
};
} // namespace

TEST_CASE("Ctrl and Shift select several entities in the viewport, and so does a box around them")
{
	FBoxesFixture Fixture;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	using FEntities = std::vector<FEntity>;
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Left = Fixture.Boxes[0];
	const FEntity Middle = Fixture.Boxes[1];
	const FEntity Right = Fixture.Boxes[2];
	// Beside the gizmo of the one that is selected.
	const auto OnBox = [&](FEntity Box)
	{ return Fixture.ToScreen(Fixture.GetPosition(Box) + glm::vec3(-0.35f, -0.35f, 0.5f)); };

	Fixture.Click(OnBox(Left));
	CHECK(Session.GetSelectedEntities() == FEntities{Left});
	Fixture.HoldKey(ImGuiMod_Ctrl, true);
	Fixture.Click(OnBox(Right));
	CHECK(Session.GetSelectedEntities() == FEntities{Left, Right});
	Fixture.Click(OnBox(Left));
	CHECK(Session.GetSelectedEntities() == FEntities{Right});
	Fixture.HoldKey(ImGuiMod_Ctrl, false);
	Fixture.HoldKey(ImGuiMod_Shift, true);
	Fixture.Click(OnBox(Middle));
	Fixture.Click(OnBox(Right));
	CHECK(Session.GetSelectedEntities() == FEntities{Right, Middle});
	Fixture.HoldKey(ImGuiMod_Shift, false);

	// A box over nothing that is in front, around the middle and the right one.
	const glm::vec2 TopRight = Fixture.ToScreen(glm::vec3(3.0f, 4.0f, 0.0f));
	const glm::vec2 BottomMiddle = Fixture.ToScreen(glm::vec3(-0.7f, 1.0f, 0.0f));
	Fixture.Drag(ImGuiMouseButton_Left, TopRight, BottomMiddle);
	CHECK(Session.GetSelectedEntities() == FEntities{Middle, Right});
	// With Shift it adds what is in it.
	Session.Select(Left);
	Fixture.HoldKey(ImGuiMod_Shift, true);
	Fixture.Drag(ImGuiMouseButton_Left, TopRight, Fixture.ToScreen(glm::vec3(1.2f, 1.0f, 0.0f)));
	Fixture.HoldKey(ImGuiMod_Shift, false);
	CHECK(Session.GetSelectedEntities() == FEntities{Left, Right});
	// None of that is an edit, and a click on nothing clears it.
	CHECK_FALSE(Session.IsModified());
	Fixture.Click(TopRight);
	CHECK(Session.GetSelectedEntities().empty());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The gizmo moves all that is selected, as one undo step")
{
	FBoxesFixture Fixture;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Left = Fixture.Boxes[0];
	const FEntity Middle = Fixture.Boxes[1];
	const FEntity Right = Fixture.Boxes[2];
	Session.SetSelection(std::vector<FEntity>{Left, Middle});
	Fixture.Frames(2);
	const glm::vec2 Arrow = Fixture.FindArrow(Fixture.GetPosition(Middle));
	Fixture.Drag(ImGuiMouseButton_Left, Arrow, Arrow + glm::vec2(70.0f, 0.0f));
	const float Way = Fixture.GetPosition(Middle).x;
	CHECK(Way > 0.1f);
	CHECK(glm::distance(Fixture.GetPosition(Left), glm::vec3(-2.0f + Way, 2.0f, 0.0f)) < 1e-4f);
	CHECK(Fixture.GetPosition(Right) == glm::vec3(2.0f, 2.0f, 0.0f));
	CHECK(Session.GetSelectedEntities().size() == 2);

	// Another drag goes on from there.
	const glm::vec2 Again = Fixture.FindArrow(Fixture.GetPosition(Middle));
	Fixture.Drag(ImGuiMouseButton_Left, Again, Again - glm::vec2(30.0f, 0.0f));
	const float Back = Fixture.GetPosition(Middle).x;
	CHECK(Back < Way);
	CHECK(glm::distance(Fixture.GetPosition(Left), glm::vec3(-2.0f + Back, 2.0f, 0.0f)) < 1e-4f);
	Fixture.PressCtrlShortcut(ImGuiKey_Z);
	Fixture.PressCtrlShortcut(ImGuiKey_Z);
	CHECK(Fixture.GetPosition(Fixture.Find("Left")) == glm::vec3(-2.0f, 2.0f, 0.0f));
	CHECK(Fixture.GetPosition(Fixture.Find("Middle")) == glm::vec3(0.0f, 2.0f, 0.0f));
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetSelectedEntities().size() == 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Keys select all, group, take groups apart and put the selection on the floor")
{
	FBoxesFixture Fixture;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditorSession& Session = Fixture.Editor->GetSession();
	Fixture.PressCtrlShortcut(ImGuiKey_A);
	CHECK(Session.GetSelectedEntities().size() == 4);

	Session.SetSelection(std::vector<FEntity>{Fixture.Boxes[0], Fixture.Boxes[2]});
	Fixture.PressCtrlShortcut(ImGuiKey_G);
	const FEntity Group = Fixture.Find("Group");
	REQUIRE_FALSE(Group.IsNull());
	CHECK(Session.GetScene().GetParent(Fixture.Boxes[2]) == Group);
	// Below the middle of the two, which is on the floor after End, with both.
	CHECK(glm::distance(Fixture.GetPosition(Group), glm::vec3(0.0f, 1.5f, 0.0f)) < 1e-4f);
	Fixture.MoveMouse(Fixture.GetViewportCenter());
	Fixture.PressKey(ImGuiKey_End);
	CHECK(glm::distance(Fixture.GetPosition(Group), glm::vec3(0.0f)) < 1e-4f);
	CHECK(Session.GetUndoDescription() == "Snap to Floor");

	Fixture.HoldKey(ImGuiMod_Shift, true);
	Fixture.PressKey(ImGuiKey_G);
	Fixture.HoldKey(ImGuiMod_Shift, false);
	CHECK(Fixture.Find("Group").IsNull());
	CHECK(glm::distance(Fixture.GetPosition(Fixture.Boxes[0]), glm::vec3(-2.0f, 0.5f, 0.0f)) < 1e-4f);
	CHECK(Session.GetSelectedEntities().size() == 2);

	// F shows them all.
	Fixture.PressKey(ImGuiKey_F);
	CHECK(glm::distance(Fixture.Editor->GetViewport().GetCamera().GetTarget(), glm::vec3(0.0f, 0.5f, 0.0f)) < 1e-4f);
	Fixture.PressKey(ImGuiKey_Delete);
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Things are placed on the surface under the mouse, and in front of walls")
{
	FBoxesFixture Fixture;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const FRenderer& Renderer = Fixture.Editor->GetRenderer();
	const ImRect Rect = Fixture.GetViewportRect();
	const auto GetPixel = [&](const glm::vec3& Point)
	{ return Fixture.ToScreen(Point) - glm::vec2(Rect.Min.x, Rect.Min.y); };
	const FJson Crate = *ParseJson(R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Crate", "Components": { "Transform": { "Position": [0, 0.25, 0], "Scale": [0.5, 0.5, 0.5] },
			"MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })");

	// On top of a box.
	const FPlacement Top = Fixture.GetPlacement(GetPixel(glm::vec3(0.1f, 2.5f, 0.2f)));
	CHECK(glm::distance(Top.Offset.World, glm::vec3(0.1f, 2.5f, 0.2f)) < 1e-3f);
	CHECK(glm::distance(Top.Normal, glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-4f);
	Viewport.Place(Session, Renderer, Crate, Top, "the crate");
	CHECK(glm::distance(Fixture.GetPosition(Session.GetSelection()), Top.Offset.World + glm::vec3(0.0f, 0.25f, 0.0f)) <
		  1e-4f);
	CHECK(Session.GetUndoDescription() == "Place Crate");
	REQUIRE(Session.Undo());

	// At its front: outside of it, touching it, the middle where the mouse points.
	const FPlacement Front = Fixture.GetPlacement(GetPixel(glm::vec3(0.1f, 2.1f, 0.5f)));
	CHECK(glm::distance(Front.Normal, glm::vec3(0.0f, 0.0f, 1.0f)) < 1e-4f);
	Viewport.Place(Session, Renderer, Crate, Front, "the crate");
	CHECK(glm::distance(Fixture.GetPosition(Session.GetSelection()), glm::vec3(0.1f, 2.1f, 0.75f)) < 1e-3f);
	CHECK(Session.GetUndoDescription() == "Place Crate");
	REQUIRE(Session.Undo());
	CHECK_FALSE(Session.CanUndo());

	// What cannot be placed changes nothing.
	FScopedLogCapture Capture;
	Viewport.Place(Session, Renderer, FJson(3), Front, "the number");
	CHECK_FALSE(Session.CanUndo());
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

TEST_CASE("The viewport camera looks with the right button, orbits, dollies, pans and zooms, and W, E and R switch "
		  "gizmo modes")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(3);
	FEditorCamera& Camera = Fixture.Editor->GetViewport().GetCamera();
	const glm::vec2 Center = Fixture.GetViewportCenter();

	// The right button turns the camera where it stands.
	const float Yaw = Camera.GetYaw();
	const glm::vec3 Position = Camera.GetPosition();
	Fixture.Drag(ImGuiMouseButton_Right, Center, Center + glm::vec2(60.0f, 0.0f));
	CHECK(Camera.GetYaw() != doctest::Approx(Yaw));
	CHECK(glm::length(Camera.GetPosition() - Position) < 1e-3f);

	// Alt and the left button orbit around the target, without picking.
	const float Pitch = Camera.GetPitch();
	const glm::vec3 OrbitTarget = Camera.GetTarget();
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
	Fixture.Drag(ImGuiMouseButton_Left, Center, Center + glm::vec2(0.0f, 40.0f));
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
	Fixture.Frames(1);
	CHECK(Camera.GetPitch() != doctest::Approx(Pitch));
	CHECK(Camera.GetTarget() == OrbitTarget);

	// Alt and the right button come closer when dragged right.
	const float DollyFrom = Camera.GetDistance();
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
	Fixture.Drag(ImGuiMouseButton_Right, Center, Center + glm::vec2(40.0f, 0.0f));
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
	Fixture.Frames(1);
	CHECK(Camera.GetDistance() < DollyFrom);
	CHECK(Camera.GetTarget() == OrbitTarget);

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

TEST_CASE("Holding the right button flies the viewport camera with W, A, S, D, Q and E, and the wheel sets its speed")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(3);
	FEditorCamera& Camera = Fixture.Editor->GetViewport().GetCamera();
	FTransformGizmo& Gizmo = Fixture.Editor->GetViewport().GetGizmo();
	const glm::vec2 Center = Fixture.GetViewportCenter();
	const auto HoldKey = [&Fixture](ImGuiKey Key, int32 NumFrames)
	{
		ImGui::GetIO().AddKeyEvent(Key, true);
		Fixture.Frames(NumFrames);
		ImGui::GetIO().AddKeyEvent(Key, false);
		Fixture.Frames(1);
	};

	// Without the button, W is the gizmo's and the camera stays.
	Fixture.MoveMouse(Center);
	Fixture.PressKey(ImGuiKey_E);
	REQUIRE(Gizmo.Operation == EGizmoOperation::Rotate);
	const glm::vec3 Start = Camera.GetPosition();
	HoldKey(ImGuiKey_W, 10);
	CHECK(Gizmo.Operation == EGizmoOperation::Translate);
	CHECK(Camera.GetPosition() == Start);

	Fixture.MoveMouse(Center);
	Fixture.SetButton(ImGuiMouseButton_Right, true);
	CHECK(Fixture.Editor->GetViewport().IsFlying());
	const glm::vec3 Forward = -glm::vec3(Camera.GetCameraToWorld()[2]);
	const float Distance = Camera.GetDistance();

	// W flies forwards (frames of 1/60 s, so 30 frames are half a second), and the gizmo keys stand aside.
	glm::vec3 Before = Camera.GetPosition();
	HoldKey(ImGuiKey_W, 30);
	const glm::vec3 Moved = Camera.GetPosition() - Before;
	CHECK(glm::dot(Moved, Forward) > 0.9f * glm::length(Moved));
	CHECK(glm::length(Moved) == doctest::Approx(FEditorCamera::DefaultFlySpeed * 0.5f).epsilon(0.1));
	CHECK(Camera.GetDistance() == doctest::Approx(Distance));
	CHECK(Gizmo.Operation == EGizmoOperation::Translate);

	// E flies up, and is no gizmo key now.
	Before = Camera.GetPosition();
	HoldKey(ImGuiKey_E, 10);
	CHECK(Camera.GetPosition().y > Before.y);
	CHECK(Gizmo.Operation == EGizmoOperation::Translate);

	// S and A fly back and left; Q down.
	Before = Camera.GetPosition();
	HoldKey(ImGuiKey_S, 10);
	CHECK(glm::dot(Camera.GetPosition() - Before, Forward) < 0.0f);
	Before = Camera.GetPosition();
	HoldKey(ImGuiKey_A, 10);
	CHECK(glm::dot(Camera.GetPosition() - Before, glm::vec3(Camera.GetCameraToWorld()[0])) < 0.0f);
	Before = Camera.GetPosition();
	HoldKey(ImGuiKey_Q, 10);
	CHECK(Camera.GetPosition().y < Before.y);

	// The wheel changes the speed, not the distance.
	ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
	Fixture.Frames(1);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::DefaultFlySpeed * 1.5625f));
	CHECK(Camera.GetDistance() == doctest::Approx(Distance));

	// Letting go ends the flight: W is the gizmo's again.
	Fixture.SetButton(ImGuiMouseButton_Right, false);
	CHECK_FALSE(Fixture.Editor->GetViewport().IsFlying());
	Fixture.PressKey(ImGuiKey_R);
	Before = Camera.GetPosition();
	HoldKey(ImGuiKey_W, 10);
	CHECK(Camera.GetPosition() == Before);
	CHECK(Gizmo.Operation == EGizmoOperation::Translate);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** A stand-in for physics: every fixed step moves each mesh 1 m/s along +X. Records its lifetime for the tests. */
class FMoveMeshesSystem : public FSystem
{
public:
	struct FLife
	{
		int32 NumCreated = 0;
		int32 NumDestroyed = 0;
		/** Meshes the scene held when the system was destroyed: the scene must still be the played one then. */
		uint32 MeshesAtDestruction = 0;
	};

	FMoveMeshesSystem(FScene& InScene, FLife& InLife) : Scene(InScene), Life(InLife) { ++Life.NumCreated; }

	~FMoveMeshesSystem() override
	{
		++Life.NumDestroyed;
		Scene.GetRegistry().ForEach<FMeshRendererComponent>([this](FEntity, const FMeshRendererComponent&)
															{ ++Life.MeshesAtDestruction; });
	}

	void OnFixedUpdate(FScene& InScene, double FixedDeltaSeconds) override
	{
		InScene.GetRegistry().ForEach<FMeshRendererComponent, FTransformComponent>(
			[FixedDeltaSeconds](FEntity, const FMeshRendererComponent&, FTransformComponent& Transform)
			{ Transform.Position.x += static_cast<float>(FixedDeltaSeconds); });
	}

private:
	FScene& Scene;
	FLife& Life;
};

#define REQUIRE_PLAYING_EDITOR_FIXTURE(Name, Life)                                                                     \
	FEditorFixture Name;                                                                                               \
	Name.PlaySystems = [&Life](FScene& Scene, FEngineLoop& Loop)                                                       \
	{ Loop.AddSystem(std::make_unique<FMoveMeshesSystem>(Scene, Life)); };                                             \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
} // namespace

TEST_CASE("Play runs the play systems on the scene, and Stop brings the scene back as it was")
{
	FMoveMeshesSystem::FLife Life;
	REQUIRE_PLAYING_EDITOR_FIXTURE(Fixture, Life);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Box = Fixture.Find("Box");
	Session.Select(Box);
	Fixture.Frames(1);
	CHECK_FALSE(Fixture.Editor->IsPlaying());
	CHECK(Fixture.Editor->GetPlayFrameCount() == 0);

	REQUIRE(Fixture.Editor->Play());
	CHECK_FALSE(Fixture.Editor->Play());
	CHECK(Life.NumCreated == 1);
	Fixture.Frames(30);
	CHECK(Fixture.Editor->GetPlayFrameCount() == 30);
	const float Moved = Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Box).Position.x;
	CHECK(Moved == doctest::Approx(0.5f).epsilon(0.05));
	// Playing is not editing: nothing to undo, nothing unsaved, and saving is refused.
	CHECK_FALSE(Session.IsModified());
	CHECK_FALSE(Session.CanUndo());
	const std::string Saved = WriteJson(*LoadJsonFile(Fixture.Project / "Level.scene.json"));
	Fixture.PressCtrlShortcut(ImGuiKey_S);
	CHECK(WriteJson(*LoadJsonFile(Fixture.Project / "Level.scene.json")) == Saved);

	REQUIRE(Fixture.Editor->Stop());
	CHECK_FALSE(Fixture.Editor->Stop());
	CHECK(Life.NumDestroyed == 1);
	CHECK(Life.MeshesAtDestruction == 1);
	CHECK(Fixture.Editor->GetPlayFrameCount() == 0);
	const FEntity Restored = Fixture.Find("Box");
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Restored).Position.x == 0.0f);
	CHECK(Session.GetSelection() == Restored);
	CHECK_FALSE(Session.IsModified());

	// Frames after stopping run no systems.
	Fixture.Frames(5);
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Restored).Position.x == 0.0f);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The main toolbar's buttons play, pause, step, resume and stop the game")
{
	FMoveMeshesSystem::FLife Life;
	REQUIRE_PLAYING_EDITOR_FIXTURE(Fixture, Life);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	const auto BoxX = [&Fixture]
	{
		return Fixture.Editor->GetSession()
			.GetScene()
			.GetRegistry()
			.GetComponent<FTransformComponent>(Fixture.Find("Box"))
			.Position.x;
	};
	Fixture.Frames(1);
	// Only the buttons that do something now are there.
	CHECK_FALSE(Fixture.FindToolbarButton(ToolbarStopId).has_value());

	const std::optional<glm::vec2> Play = Fixture.FindToolbarButton(ToolbarPlayId);
	REQUIRE(Play.has_value());
	Fixture.Click(*Play);
	REQUIRE(Fixture.Editor->IsPlaying());
	CHECK_FALSE(Fixture.FindToolbarButton(ToolbarPlayId).has_value());

	const std::optional<glm::vec2> Pause = Fixture.FindToolbarButton(ToolbarPauseId);
	REQUIRE(Pause.has_value());
	Fixture.Click(*Pause);
	CHECK(Fixture.Editor->IsPaused());

	const std::optional<glm::vec2> Step = Fixture.FindToolbarButton(ToolbarStepId);
	REQUIRE(Step.has_value());
	const float Before = BoxX();
	Fixture.Click(*Step);
	Fixture.Frames(1);
	CHECK(BoxX() == doctest::Approx(Before + static_cast<float>(FEditor::PlayFixedDeltaSeconds)));
	CHECK(Fixture.Editor->IsPaused());

	const std::optional<glm::vec2> Resume = Fixture.FindToolbarButton(ToolbarResumeId);
	REQUIRE(Resume.has_value());
	Fixture.Click(*Resume);
	CHECK_FALSE(Fixture.Editor->IsPaused());

	const std::optional<glm::vec2> Stop = Fixture.FindToolbarButton(ToolbarStopId);
	REQUIRE(Stop.has_value());
	Fixture.Click(*Stop);
	CHECK_FALSE(Fixture.Editor->IsPlaying());
	CHECK(BoxX() == 0.0f);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Play mode pauses, steps one fixed update at a time, and answers to Ctrl+P and Ctrl+Shift+P")
{
	FMoveMeshesSystem::FLife Life;
	REQUIRE_PLAYING_EDITOR_FIXTURE(Fixture, Life);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	const auto BoxX = [&Fixture]
	{
		return Fixture.Editor->GetSession()
			.GetScene()
			.GetRegistry()
			.GetComponent<FTransformComponent>(Fixture.Find("Box"))
			.Position.x;
	};
	Fixture.Frames(1);

	Fixture.PressCtrlShortcut(ImGuiKey_P);
	REQUIRE(Fixture.Editor->IsPlaying());
	Fixture.Frames(3);
	const float Before = BoxX();
	CHECK(Before > 0.0f);

	Fixture.Editor->SetPaused(true);
	Fixture.Frames(5);
	CHECK(BoxX() == Before);
	Fixture.Editor->StepFrame();
	Fixture.Frames(1);
	CHECK(BoxX() == doctest::Approx(Before + static_cast<float>(FEditor::PlayFixedDeltaSeconds)));
	Fixture.Frames(2);
	CHECK(BoxX() == doctest::Approx(Before + static_cast<float>(FEditor::PlayFixedDeltaSeconds)));

	// Ctrl+Shift+P resumes.
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
	Fixture.PressCtrlShortcut(ImGuiKey_P);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
	Fixture.Frames(1);
	CHECK_FALSE(Fixture.Editor->IsPaused());
	CHECK(Fixture.Editor->IsPlaying());

	// Ctrl+N does nothing while playing; Ctrl+P stops.
	Fixture.PressCtrlShortcut(ImGuiKey_N);
	CHECK(Fixture.Editor->IsPlaying());
	CHECK_FALSE(Fixture.Find("Box").IsNull());
	Fixture.PressCtrlShortcut(ImGuiKey_P);
	CHECK_FALSE(Fixture.Editor->IsPlaying());
	CHECK(BoxX() == 0.0f);

	// Quitting while playing stops first, so the systems let go of the scene.
	REQUIRE(Fixture.Editor->Play());
	Fixture.Editor->RequestQuit();
	CHECK(Fixture.Editor->WantsToQuit());
	CHECK_FALSE(Fixture.Editor->IsPlaying());
	CHECK(Life.NumCreated == 2);
	CHECK(Life.NumDestroyed == 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The viewport can look through the scene's own camera")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const auto CenterPixel = [&Fixture]
	{
		std::vector<uint8> Pixels;
		nvrhi::ITexture* Scene = Fixture.Editor->GetViewport().GetSceneTexture();
		REQUIRE(Fixture.Device->ReadbackTexture(Scene, Pixels));
		return GetPixel(Pixels, Scene->getDesc().width, Scene->getDesc().width / 2, Scene->getDesc().height / 4);
	};

	// No camera in the scene: nothing to look through.
	Viewport.SetUseSceneCamera(true);
	Fixture.Frames(2);
	const FPixel Empty = CenterPixel();
	CHECK_FALSE((Empty.R > 150 && Empty.G < 80 && Empty.B > 150));

	// A camera looking away from the box with a magenta background.
	const FEntity Camera = Session.CreateEntity("Camera");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	Registry.AddComponent<FCameraComponent>(Camera).ClearColor = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
	Registry.GetComponent<FTransformComponent>(Camera).Position = glm::vec3(0.0f, 0.0f, -10.0f);
	Session.Select(NullEntity);
	Fixture.Frames(2);
	const FPixel Through = CenterPixel();
	CHECK(Through.R > 150);
	CHECK(Through.G < 80);
	CHECK(Through.B > 150);

	// The editor's tools are off: a click picks nothing.
	Fixture.Click(Fixture.GetViewportCenter());
	CHECK(Session.GetSelection().IsNull());

	Viewport.SetUseSceneCamera(false);
	Fixture.Frames(2);
	CHECK_FALSE(Viewport.IsUsingSceneCamera());
	const FPixel Back = CenterPixel();
	CHECK_FALSE((Back.R > 150 && Back.G < 80 && Back.B > 150));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Scripts reload on Ctrl+R and when their assemblies change, the running ones too while playing")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FFakeEditorScripting Scripting;
	FEditor& Editor = *Fixture.Editor;
	CHECK_FALSE(Editor.ReloadCode());
	Editor.SetScripting(&Scripting);
	CHECK(Editor.GetScripting() == &Scripting);
	Fixture.Frames(1);

	Fixture.PressCtrlShortcut(ImGuiKey_R);
	CHECK(Scripting.NumReloads == 1);
	REQUIRE(Scripting.LastPlayScene.has_value());
	CHECK(*Scripting.LastPlayScene == nullptr);
	// Ctrl+R is not the viewport's R (scale).
	CHECK(Editor.GetViewport().GetGizmo().Operation == EGizmoOperation::Translate);

	// The assemblies are checked about once a second; a change reloads them.
	const auto Advance = [&Fixture](double Seconds)
	{
		Fixture.Editor->Frame(Seconds, Fixture.Target);
		Fixture.Device->EndOffscreenFrame();
	};
	const int32 PollsBefore = Scripting.NumPolls;
	Advance(0.4);
	CHECK(Scripting.NumPolls == PollsBefore);
	Advance(0.7);
	CHECK(Scripting.NumPolls == PollsBefore + 1);
	CHECK(Scripting.NumReloads == 1);
	Scripting.bChanged = true;
	Advance(1.1);
	CHECK(Scripting.NumReloads == 2);

	// While playing, the scene being played is reloaded.
	REQUIRE(Editor.Play());
	Fixture.PressCtrlShortcut(ImGuiKey_R);
	CHECK(Scripting.NumReloads == 3);
	CHECK(*Scripting.LastPlayScene == &Editor.GetSession().GetScene());
	Editor.Stop();
	Editor.SetScripting(nullptr);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("While playing, the game gets the input when the viewport has focus, and the viewport's keys stand aside")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	Fixture.Frames(3);
	const ImRect Rect = Fixture.GetViewportRect();
	const glm::vec2 Inside(Rect.Max.x - 10.0f, Rect.Max.y - 10.0f);
	Fixture.Click(Inside);
	CHECK(Editor.GetViewport().IsFocused());
	CHECK_FALSE(Editor.WantsGameInput());

	REQUIRE(Editor.Play());
	Fixture.Frames(1);
	CHECK(Editor.WantsGameInput());
	Fixture.PressKey(ImGuiKey_E);
	CHECK(Editor.GetViewport().GetGizmo().Operation == EGizmoOperation::Translate);
	// Nor do the arrow keys and Space, which choose from the game's menu, go through the viewport's buttons.
	Fixture.PressKey(ImGuiKey_RightArrow);
	CHECK_FALSE(ImGui::GetIO().NavActive);
	CHECK_FALSE(ImGui::GetIO().NavVisible);
	const bool bShowedNavMesh = Editor.GetViewport().IsShowingNavMesh();
	for (int32 Press = 0; Press < 12; ++Press)
	{
		Fixture.PressKey(ImGuiKey_RightArrow);
		Fixture.PressKey(ImGuiKey_Space);
	}
	CHECK(Editor.GetViewport().IsShowingNavMesh() == bShowedNavMesh);
	CHECK(Editor.IsPlaying());

	// The viewport's image is the game's screen, as a window is an exported game's.
	FInputState Window;
	Window.SetScreenSize(glm::dvec2(1920.0, 1080.0));
	Window.SetCursorPosition(glm::dvec2(Inside));
	Editor.UpdateGameInput(Window);
	const glm::vec2 Size = Editor.GetViewport().GetImageSize();
	CHECK(Editor.GetGameInput().GetScreenSize() == glm::dvec2(Size));
	CHECK(Editor.GetGameInput().GetCursorPosition() == glm::dvec2(Size - 10.0f));

	// While the right button flies the editor camera, the keys are the camera's.
	Fixture.MoveMouse(Fixture.GetViewportCenter());
	Fixture.SetButton(ImGuiMouseButton_Right, true);
	CHECK(Editor.GetViewport().IsFlying());
	CHECK_FALSE(Editor.WantsGameInput());
	Editor.UpdateGameInput(Window);
	CHECK_FALSE(Editor.GetGameInput().HasCursorPosition());
	Fixture.SetButton(ImGuiMouseButton_Right, false);
	CHECK(Editor.WantsGameInput());

	// Another panel takes the focus: the game no longer gets input.
	const ImGuiWindow* Hierarchy = ImGui::FindWindowByName(OutlinerPanelName);
	REQUIRE(Hierarchy != nullptr);
	Fixture.Click(glm::vec2(Hierarchy->InnerRect.GetCenter().x, Hierarchy->InnerRect.Max.y - 10.0f));
	CHECK_FALSE(Editor.GetViewport().IsFocused());
	CHECK_FALSE(Editor.WantsGameInput());

	Editor.Stop();
	Fixture.Click(Inside);
	Fixture.PressKey(ImGuiKey_E);
	CHECK(Editor.GetViewport().GetGizmo().Operation == EGizmoOperation::Rotate);
	CHECK_FALSE(Editor.WantsGameInput());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Playing a menu without a camera shows it as the game does")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	FScene& Scene = Editor.GetSession().GetScene();
	const FEntity Button = Editor.GetSession().CreateEntity("Play");
	Scene.GetRegistry().AddComponent<FWidgetComponent>(Button);
	REQUIRE(Scene.FindViewCamera().IsNull());
	Fixture.Frames(2);
	REQUIRE(Editor.Play());
	Fixture.Frames(1);
	CHECK(Editor.GetViewport().IsUsingSceneCamera());
	REQUIRE(Editor.Stop());
	CHECK_FALSE(Editor.GetViewport().IsUsingSceneCamera());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** Stands in for a game mode: makes the player's camera in its first frame, and asks for the mouse or not. */
class FMouseGameSystem : public FSystem
{
public:
	FMouseGameSystem(FEngineLoop& InLoop, const bool& bInWantsMouse) : Loop(InLoop), bWantsMouse(bInWantsMouse) {}

	void OnUpdate(FScene& Scene, double) override
	{
		if (!bCameraMade)
		{
			bCameraMade = true;
			Scene.GetRegistry().AddComponent<FCameraComponent>(Scene.CreateEntity("Player Camera"));
		}
		Loop.SetWantsMouseCapture(bWantsMouse);
	}

private:
	FEngineLoop& Loop;
	const bool& bWantsMouse;
	bool bCameraMade = false;
};
} // namespace

TEST_CASE("Playing looks through the game's camera and gives it the mouse, which Shift+F1 frees and a click gives back")
{
	bool bWantsMouse = true;
	FEditorFixture Fixture;
	Fixture.PlaySystems = [&bWantsMouse](FScene&, FEngineLoop& Loop)
	{ Loop.AddSystem(std::make_unique<FMouseGameSystem>(Loop, bWantsMouse)); };
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditor& Editor = *Fixture.Editor;
	FViewportPanel& Viewport = Editor.GetViewport();
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	Fixture.Frames(3);
	const ImGuiWindow* Outliner = ImGui::FindWindowByName(OutlinerPanelName);
	REQUIRE(Outliner != nullptr);
	Fixture.Click(glm::vec2(Outliner->InnerRect.GetCenter().x, Outliner->InnerRect.Max.y - 10.0f));
	CHECK_FALSE(Viewport.IsFocused());
	const auto LogSays = [&Editor](const char* Text)
	{
		bool bFound = false;
		Editor.GetLog().ForEach([&](const FEditorLogLine& Line)
								{ bFound |= Line.Message.find(Text) != std::string::npos; });
		return bFound;
	};
	const auto UiIgnoresMouse = [] { return (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse) != 0; };

	// The viewport takes the keyboard, looks through the camera the game made, and the game takes the mouse.
	REQUIRE(Editor.Play());
	Fixture.Frames(1);
	CHECK(Viewport.IsFocused());
	CHECK(Viewport.IsUsingSceneCamera());
	CHECK(Editor.WantsMouseCapture());
	CHECK(Editor.WantsGameInput());
	CHECK(LogSays("Shift+F1 frees it"));
	Fixture.Frames(1);
	CHECK(UiIgnoresMouse());

	// Shift+F1 frees it, and the game hears nothing until a click in the viewport gives the mouse back.
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
	Fixture.Frames(1);
	Fixture.PressKey(ImGuiKey_F1);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
	Fixture.Frames(1);
	CHECK_FALSE(Editor.WantsMouseCapture());
	CHECK_FALSE(Editor.WantsGameInput());
	CHECK_FALSE(UiIgnoresMouse());
	Fixture.Click(Fixture.GetViewportCenter());
	CHECK(Editor.WantsMouseCapture());
	CHECK(Editor.WantsGameInput());

	// A game that shows the cursor has the input without the mouse, and takes the mouse again when it hides it.
	bWantsMouse = false;
	Fixture.Frames(1);
	CHECK_FALSE(Editor.WantsMouseCapture());
	CHECK(Editor.WantsGameInput());
	bWantsMouse = true;
	Fixture.Frames(1);
	CHECK(Editor.WantsMouseCapture());

	// The window losing focus, pausing and looking through the editor camera free the mouse.
	ImGui::GetIO().AddFocusEvent(false);
	Fixture.Frames(1);
	CHECK_FALSE(Editor.WantsMouseCapture());
	ImGui::GetIO().AddFocusEvent(true);
	Fixture.Frames(1);
	Fixture.Click(Fixture.GetViewportCenter());
	CHECK(Editor.WantsMouseCapture());
	Editor.SetPaused(true);
	CHECK_FALSE(Editor.WantsMouseCapture());
	Editor.SetPaused(false);
	CHECK_FALSE(Editor.WantsMouseCapture());
	Fixture.Click(Fixture.GetViewportCenter());
	CHECK(Editor.WantsMouseCapture());
	Viewport.SetUseSceneCamera(false);
	CHECK_FALSE(Editor.WantsMouseCapture());

	// Stopping frees it, and the viewport looks through the editor camera again, as before playing.
	Viewport.SetUseSceneCamera(true);
	CHECK(Editor.WantsMouseCapture());
	REQUIRE(Editor.Stop());
	CHECK_FALSE(Editor.WantsMouseCapture());
	CHECK_FALSE(Viewport.IsUsingSceneCamera());
	Fixture.Frames(1);
	CHECK_FALSE(UiIgnoresMouse());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** Draws editor frames until compiling has finished, for at most 30 seconds. */
bool FinishCompile(FEditorFixture& Fixture)
{
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	while (Fixture.Editor->IsCompiling() && std::chrono::steady_clock::now() < Deadline)
	{
		Fixture.Frames(1);
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return !Fixture.Editor->IsCompiling();
}

/** The log panel's lines of a verbosity that contain Text. */
int32 CountLogLines(FEditor& Editor, ELogVerbosity Verbosity, std::string_view Text)
{
	int32 Count = 0;
	Editor.GetLog().ForEach(
		[&](const FEditorLogLine& Line)
		{ Count += Line.Verbosity == Verbosity && Line.Message.find(Text) != std::string::npos ? 1 : 0; });
	return Count;
}
} // namespace

TEST_CASE("Ctrl+B compiles the code in the background and reloads it when that succeeds")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FFakeEditorScripting Scripting;
	FEditor& Editor = *Fixture.Editor;
	Editor.SetScripting(&Scripting);
	Fixture.Frames(1);
	CHECK_FALSE(Editor.CanCompile());
	CHECK_FALSE(Editor.Compile());

	Editor.SetScriptBuild(MakeTestChild(0, {"Game -> Game.dll", "Game.cs(1,1): warning CS0168: unused"}));
	CHECK(Editor.CanCompile());
	Fixture.PressCtrlShortcut(ImGuiKey_B);
	REQUIRE(FinishCompile(Fixture));
	CHECK(Scripting.NumReloads == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Game -> Game.dll") == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Warning, "warning CS0168") == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Compiling succeeded") == 1);

	// A failed build reloads nothing: the scripts keep running as they were.
	Editor.SetScriptBuild(MakeTestChild(1, {"Game.cs(2,3): error CS1002: ; expected"}));
	REQUIRE(Editor.Compile());
	CHECK_FALSE(Editor.Compile());
	REQUIRE(FinishCompile(Fixture));
	CHECK(Scripting.NumReloads == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "error CS1002") == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "Compiling failed (exit code 1)") == 1);

	// A build can be cancelled, and the editor lets go of a running one.
	Editor.SetScriptBuild(MakeTestChild(0, {"sleep"}));
	REQUIRE(Editor.Compile());
	Fixture.Frames(2);
	CHECK(Editor.IsCompiling());
	Editor.CancelCompile();
	CHECK_FALSE(Editor.IsCompiling());
	CHECK(Scripting.NumReloads == 1);
	REQUIRE(Editor.Compile());
	Editor.SetScripting(nullptr);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A build command that cannot start is reported and leaves no build running")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FProcessDesc Missing;
	Missing.Program = "pp_there_is_no_such_build_tool";
	Fixture.Editor->SetScriptBuild(Missing);
	CHECK_FALSE(Fixture.Editor->Compile());
	CHECK_FALSE(Fixture.Editor->IsCompiling());
	CHECK(CountLogLines(*Fixture.Editor, ELogVerbosity::Error, "pp_there_is_no_such_build_tool") == 1);
}

namespace
{
/** File dialogs that answer with a prepared choice and remember what they were asked. */
struct FFakeFileDialogs
{
	FFileDialogChoice Answer;
	/** The file dialogs shown: true for a save dialog. */
	std::vector<std::pair<bool, FFileDialogDesc>> Asked;
	std::vector<FFileDialogDesc> FolderPicks;

	FEditorFileDialogs Make()
	{
		FEditorFileDialogs Dialogs;
		Dialogs.Open = [this](const FFileDialogDesc& Desc)
		{
			Asked.emplace_back(false, Desc);
			return Answer;
		};
		Dialogs.Save = [this](const FFileDialogDesc& Desc)
		{
			Asked.emplace_back(true, Desc);
			return Answer;
		};
		Dialogs.PickFolder = [this](const FFileDialogDesc& Desc)
		{
			FolderPicks.push_back(Desc);
			return Answer;
		};
		return Dialogs;
	}
};

FFileDialogChoice MakeChoice(EFileDialogResult Result, const std::filesystem::path& Path = {}, std::string Error = {})
{
	return FFileDialogChoice{Result, Path, std::move(Error)};
}

/** The name of the topmost modal popup, or an empty string. */
std::string GetModalName()
{
	const ImGuiWindow* Modal = ImGui::GetTopMostPopupModal();
	return Modal != nullptr ? std::string(Modal->Name) : std::string();
}
} // namespace

TEST_CASE("Open and Save As choose scene files in the file dialogs, after the frame is drawn")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FFakeFileDialogs Dialogs;
	FEditor& Editor = *Fixture.Editor;
	Editor.SetFileDialogs(Dialogs.Make());
	FEditorSession& Session = Editor.GetSession();
	Fixture.Frames(1);

	// A new scene saves through the save dialog, which suggests a name in the project folder.
	Session.CreateEntity("Saved");
	const std::filesystem::path SavedFile = Fixture.Project / "Chosen.scene.json";
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, SavedFile);
	Fixture.PressCtrlShortcut(ImGuiKey_S);
	REQUIRE(Dialogs.Asked.size() == 1);
	CHECK(Dialogs.Asked[0].first);
	CHECK(Dialogs.Asked[0].second.DefaultName == "Untitled.scene.json");
	CHECK(Dialogs.Asked[0].second.DefaultFolder == Fixture.Project);
	REQUIRE(Dialogs.Asked[0].second.Filters.size() == 1);
	CHECK(Dialogs.Asked[0].second.Filters[0].Extensions == "json");
	CHECK(std::filesystem::exists(SavedFile));
	CHECK(Session.GetScenePath() == SavedFile);
	CHECK_FALSE(Session.IsModified());
	// The typed path prompt never opened.
	CHECK(GetModalName().empty());

	// Open: the dialog starts in the current scene's folder; the chosen file opens.
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, Fixture.Project / "Level.scene.json");
	Fixture.PressCtrlShortcut(ImGuiKey_O);
	REQUIRE(Dialogs.Asked.size() == 2);
	CHECK_FALSE(Dialogs.Asked[1].first);
	CHECK(Dialogs.Asked[1].second.DefaultFolder == Fixture.Project);
	CHECK(Session.GetScenePath() == Fixture.Project / "Level.scene.json");
	CHECK_FALSE(Fixture.Find("Box").IsNull());

	// Save As (Ctrl+Shift+S) suggests the current file's name.
	Dialogs.Answer = MakeChoice(EFileDialogResult::Cancelled);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
	Fixture.PressCtrlShortcut(ImGuiKey_S);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
	Fixture.Frames(1);
	REQUIRE(Dialogs.Asked.size() == 3);
	CHECK(Dialogs.Asked[2].first);
	CHECK(Dialogs.Asked[2].second.DefaultName == "Level.scene.json");

	// Opening another scene over unsaved changes still asks first.
	Session.CreateEntity("Unsaved");
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, SavedFile);
	Fixture.PressCtrlShortcut(ImGuiKey_O);
	Fixture.Frames(1);
	CHECK(Session.GetScenePath() == Fixture.Project / "Level.scene.json");
	CHECK(GetModalName().find("Unsaved Changes") != std::string::npos);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A cancelled dialog changes nothing, and a dialog that cannot be shown falls back to a typed path")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FFakeFileDialogs Dialogs;
	FEditor& Editor = *Fixture.Editor;
	Editor.SetFileDialogs(Dialogs.Make());
	Fixture.Frames(1);

	Dialogs.Answer = MakeChoice(EFileDialogResult::Cancelled);
	Fixture.PressCtrlShortcut(ImGuiKey_O);
	CHECK(Dialogs.Asked.size() == 1);
	CHECK(Editor.GetSession().GetScenePath().empty());
	CHECK(GetModalName().empty());

	Dialogs.Answer = MakeChoice(EFileDialogResult::Failed, {}, "No portal");
	Fixture.PressCtrlShortcut(ImGuiKey_O);
	Fixture.Frames(1);
	CHECK(Dialogs.Asked.size() == 2);
	CHECK(GetModalName().find("Scene File") != std::string::npos);
	int32 Warnings = 0;
	Editor.GetLog().ForEach(
		[&Warnings](const FEditorLogLine& Line)
		{
			Warnings += Line.Verbosity == ELogVerbosity::Warning && Line.Message.find("No portal") != std::string::npos;
		});
	CHECK(Warnings == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Without file dialogs, Open and Save As ask for a typed path")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(1);
	Fixture.PressCtrlShortcut(ImGuiKey_O);
	Fixture.Frames(1);
	CHECK(GetModalName().find("Scene File") != std::string::npos);
}

TEST_CASE("The selection is saved as a prefab where the save dialog or a typed path says")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FFakeFileDialogs Dialogs;
	FEditor& Editor = *Fixture.Editor;
	Editor.SetFileDialogs(Dialogs.Make());
	Fixture.Frames(1);

	// Nothing is selected.
	Editor.RequestSavePrefab();
	Fixture.Frames(1);
	CHECK(Dialogs.Asked.empty());

	// The dialog suggests the entity's name, without what files cannot be called.
	Editor.GetSession().CreateEntity("Fire: big/hot?");
	const std::filesystem::path File = Fixture.Project / "Prefabs" / "Fire.prefab.json";
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, File);
	Editor.RequestSavePrefab();
	Fixture.Frames(1);
	REQUIRE(Dialogs.Asked.size() == 1);
	CHECK(Dialogs.Asked[0].first);
	CHECK(Dialogs.Asked[0].second.DefaultFolder == Fixture.Project);
	CHECK(Dialogs.Asked[0].second.DefaultName == "Fire_ big_hot_.prefab.json");
	REQUIRE(Dialogs.Asked[0].second.Filters.size() == 1);
	CHECK(Dialogs.Asked[0].second.Filters[0].Name == "Prefab");
	CHECK(std::filesystem::exists(File));
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Saved the prefab") == 1);
	// The scene did not get a file by it.
	CHECK(Editor.GetSession().GetScenePath().empty());

	// The project has a folder for them now. Without a dialog, the typed path begins with the same suggestion, and
	// Enter takes it (see the export's test for the frames that takes).
	Dialogs.Answer = MakeChoice(EFileDialogResult::Failed, {}, "No portal");
	Editor.RequestSavePrefab();
	Fixture.Frames(4);
	REQUIRE(Dialogs.Asked.size() == 2);
	CHECK(Dialogs.Asked[1].second.DefaultFolder == Fixture.Project / "Prefabs");
	CHECK(GetModalName().find("Prefab File") != std::string::npos);
	Fixture.PressKey(ImGuiKey_Enter);
	CHECK(GetModalName().empty());
	CHECK(std::filesystem::exists(Fixture.Project / "Prefabs" / "Fire_ big_hot_.prefab.json"));
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Saved the prefab") == 2);

	// One that cannot be saved is an error in the log.
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, File / "Fire.prefab.json");
	Editor.RequestSavePrefab();
	Fixture.Frames(1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "Cannot save the prefab") == 1);

	// Not while playing.
	REQUIRE(Editor.Play());
	Editor.RequestSavePrefab();
	Fixture.Frames(1);
	CHECK(Dialogs.Asked.size() == 3);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Export Game asks for a folder in the folder dialog, or for a typed one, and exports the game there")
{
	FEditorFixture Fixture;
	Fixture.bFakePlayer = true;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditor& Editor = *Fixture.Editor;
	CHECK(Editor.CanExportGame());
	std::ofstream(Fixture.Project / "Project.json") << R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Name": "EditorGame", "StartScene": "Level.scene.json" })";
	FFakeFileDialogs Dialogs;
	Editor.SetFileDialogs(Dialogs.Make());
	Fixture.Frames(1);

	// The folder dialog comes up after the frame, in the project folder; the game goes where it says.
	const std::filesystem::path Output = Fixture.Project / "Builds" / "Game";
	Dialogs.Answer = MakeChoice(EFileDialogResult::Chosen, Output);
	Editor.RequestExportGame();
	CHECK(Dialogs.FolderPicks.empty());
	Fixture.Frames(1);
	REQUIRE(Dialogs.FolderPicks.size() == 1);
	CHECK(Dialogs.FolderPicks[0].DefaultFolder == Fixture.Project);
	CHECK(std::filesystem::exists(Output / "EditorGame.exe"));
	CHECK(std::filesystem::exists(Output / "Level.scene.json"));
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Exported the game") == 1);

	// Cancelling exports nothing.
	Dialogs.Answer = MakeChoice(EFileDialogResult::Cancelled);
	Editor.RequestExportGame();
	Fixture.Frames(1);
	CHECK(Dialogs.FolderPicks.size() == 2);
	CHECK(GetModalName().empty());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Exported the game") == 1);

	// Without a dialog, the typed path starts at the last folder exported to, and Enter exports there again.
	Dialogs.Answer = MakeChoice(EFileDialogResult::Failed, {}, "No portal");
	Editor.RequestExportGame();
	// The dialog fails after a frame and the prompt opens in the next; its field takes the keyboard in the frame after,
	// and Enter in the one after that (ImGui routes keys from the frame after they are claimed).
	Fixture.Frames(4);
	CHECK(GetModalName().find("Export Game") != std::string::npos);
	CHECK(CountLogLines(Editor, ELogVerbosity::Warning, "No portal") == 1);
	std::filesystem::remove(Output / "Level.scene.json");
	Fixture.PressKey(ImGuiKey_Enter);
	CHECK(GetModalName().empty());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Exported the game") == 2);
	CHECK(std::filesystem::exists(Output / "Level.scene.json"));

	// A failed export is an error in the log.
	CHECK_FALSE(Editor.ExportGame(Fixture.Project).bSuccess);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "Cannot export the game") == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** Asks its loop to quit in its Nth update, as a game's script calling Application.Quit does. */
class FQuitSystem : public FSystem
{
public:
	FQuitSystem(FEngineLoop& InLoop, int32 InUpdates) : Loop(InLoop), Updates(InUpdates) {}

	void OnUpdate(FScene&, double) override
	{
		if (--Updates == 0)
		{
			Loop.RequestQuit();
		}
	}

private:
	FEngineLoop& Loop;
	int32 Updates;
};
} // namespace

TEST_CASE("When the game quits, play stops and the scene comes back as it was")
{
	FEditorFixture Fixture;
	Fixture.PlaySystems = [](FScene&, FEngineLoop& Loop) { Loop.AddSystem(std::make_unique<FQuitSystem>(Loop, 3)); };
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditor& Editor = *Fixture.Editor;
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	REQUIRE(Editor.Play());
	Fixture.Frames(2);
	CHECK(Editor.IsPlaying());
	Fixture.Frames(1);
	CHECK_FALSE(Editor.IsPlaying());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "The game quit") == 1);
	CHECK_FALSE(Fixture.Find("Box").IsNull());

	// Running frames without drawing stops there too.
	REQUIRE(Editor.Play());
	CHECK(Editor.RunPlayFrames(10, FEditor::PlayFixedDeltaSeconds));
	CHECK_FALSE(Editor.IsPlaying());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "The game quit") == 2);
	CHECK_FALSE(Editor.RunPlayFrames(1, FEditor::PlayFixedDeltaSeconds));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A game that opens another scene plays on in it, and Stop brings the edited one back")
{
	FEditorFixture Fixture;
	FEngineLoop* PlayLoop = nullptr;
	std::vector<std::string> Started;
	std::vector<const FScene*> Scenes;
	Fixture.PlaySystems = [&](FScene& Scene, FEngineLoop& Loop)
	{
		PlayLoop = &Loop;
		Started.push_back(Loop.GetScenePath());
		Scenes.push_back(&Scene);
	};
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FFakeEditorScripting Scripting;
	FEditor& Editor = *Fixture.Editor;
	Editor.SetScripting(&Scripting);
	std::filesystem::create_directories(Fixture.Project / "Scenes");
	std::ofstream(Fixture.Project / "Scenes" / "Two.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Id": 0, "Name": "Boss",
			"Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
	std::ofstream(Fixture.Project / "Scenes" / "Broken.scene.json") << "{ nonsense";
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	FEditorSession& Session = Editor.GetSession();
	// Not saved: the game sees it all the same, whenever it plays this scene.
	Session.CreateEntity("Unsaved");
	Session.Select(Fixture.Find("Box"));
	CHECK(Editor.GetPlayScenePath().empty());

	REQUIRE(Editor.Play());
	Fixture.Frames(2);
	CHECK(Started == std::vector<std::string>{"Level.scene.json"});
	CHECK(Editor.GetPlayScenePath() == "Level.scene.json");
	CHECK(Scripting.NumPlayStarts == 1);

	PlayLoop->RequestScene("Scenes/Two.scene.json");
	CHECK_FALSE(Fixture.Find("Box").IsNull());
	Fixture.Frames(2);
	CHECK(Editor.IsPlaying());
	CHECK(Started.back() == "Scenes/Two.scene.json");
	CHECK(Scenes.back() == &Session.GetScene());
	CHECK(Editor.GetPlayScenePath() == "Scenes/Two.scene.json");
	CHECK(Session.IsPlayingOtherScene());
	CHECK_FALSE(Fixture.Find("Boss").IsNull());
	CHECK(Fixture.Find("Box").IsNull());
	CHECK(Session.GetSelection().IsNull());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "The game opened Scenes/Two.scene.json") == 1);
	// The file that is edited is still the same.
	CHECK(Session.GetScenePath().filename() == "Level.scene.json");

	// One that cannot be loaded leaves the one that plays.
	PlayLoop->RequestScene("Scenes/Broken.scene.json");
	Fixture.Frames(1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "Cannot load the scene Scenes/Broken.scene.json") == 1);
	CHECK(Editor.GetPlayScenePath() == "Scenes/Two.scene.json");
	CHECK(Started.size() == 2);

	// Back to the edited one, as it was at Play.
	PlayLoop->RequestScene("Level.scene.json");
	Fixture.Frames(1);
	CHECK_FALSE(Session.IsPlayingOtherScene());
	CHECK_FALSE(Fixture.Find("Unsaved").IsNull());
	CHECK(Session.GetSelection() == Fixture.Find("Box"));

	PlayLoop->RequestScene("Scenes/Two.scene.json");
	Fixture.Frames(1);
	REQUIRE(Editor.Stop());
	CHECK_FALSE(Fixture.Find("Unsaved").IsNull());
	CHECK(Session.GetSelection() == Fixture.Find("Box"));
	CHECK(Session.IsModified());
	CHECK(Editor.GetPlayScenePath().empty());
	// Only a new game is one for the scripts, not every scene.
	CHECK(Scripting.NumPlayStarts == 1);
	Editor.SetScripting(nullptr);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A game that plays in the editor has its loading scene, and shows what it streams")
{
	FEditorFixture Fixture;
	FEngineLoop* PlayLoop = nullptr;
	std::vector<std::string> Started;
	Fixture.PlaySystems = [&](FScene&, FEngineLoop& Loop)
	{
		PlayLoop = &Loop;
		Started.push_back(Loop.GetScenePath());
		FLevelLoader* const Levels = Fixture.Editor->GetLevelLoader();
		REQUIRE(Levels != nullptr);
		Levels->SetLoadingScene("Scenes/Loading.scene.json");
		Loop.AddSystem(
			std::make_unique<FLevelStreamingSystem>(Fixture.Editor->GetTypes(), Fixture.Editor->GetAssets(), *Levels));
	};
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditor& Editor = *Fixture.Editor;
	std::filesystem::create_directories(Fixture.Project / "Scenes");
	std::ofstream(Fixture.Project / "Scenes" / "Loading.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Name": "Please wait" } ] })";
	std::ofstream(Fixture.Project / "Scenes" / "Boss.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Name": "Boss",
			"Components": { "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
	std::ofstream(Fixture.Project / "Scenes" / "Two.scene.json")
		<< R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [ { "Name": "Arena",
			"Components": { "LevelStreaming": { "Scene": "Scenes/Boss.scene.json", "ShouldBeLoaded": true } } } ] })";
	REQUIRE(Editor.OpenScene("Level.scene.json"));
	CHECK(Editor.GetLevelLoader() == nullptr);
	REQUIRE(Editor.Play());
	PlayLoop->RequestScene("Scenes/Two.scene.json");
	// Real frames go on while the scene is read.
	for (int32 Frame = 0; Frame < 2000 && Editor.GetPlayScenePath() != "Scenes/Two.scene.json"; ++Frame)
	{
		Fixture.Frames(1);
	}
	REQUIRE(Editor.GetPlayScenePath() == "Scenes/Two.scene.json");
	CHECK_FALSE(Fixture.Find("Boss").IsNull());
	REQUIRE(Editor.Stop());
	CHECK(Editor.GetLevelLoader() == nullptr);

	// An agent's frames wait for it instead, so the same number of them always shows the same.
	REQUIRE(Editor.Play());
	Started.clear();
	PlayLoop->RequestScene("Scenes/Two.scene.json");
	CHECK(Editor.RunPlayFrames(3, FEditor::PlayFixedDeltaSeconds));
	CHECK(Editor.GetPlayScenePath() == "Scenes/Two.scene.json");
	CHECK(Started.back() == "Scenes/Two.scene.json");
	CHECK_FALSE(Fixture.Find("Boss").IsNull());
	// What the game streamed in is not the scene's.
	REQUIRE(Editor.Stop());
	CHECK(Fixture.Find("Boss").IsNull());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A scene that was never saved starts anew without a path")
{
	FEditorFixture Fixture;
	FEngineLoop* PlayLoop = nullptr;
	int32 NumStarted = 0;
	Fixture.PlaySystems = [&](FScene&, FEngineLoop& Loop)
	{
		PlayLoop = &Loop;
		++NumStarted;
	};
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditor& Editor = *Fixture.Editor;
	Editor.GetSession().NewScene();
	Editor.GetSession().CreateEntity("Hero");
	REQUIRE(Editor.Play());
	Editor.GetSession().GetScene().DestroyEntity(Fixture.Find("Hero"));
	PlayLoop->RequestScene(PlayLoop->GetScenePath());
	CHECK(Editor.RunPlayFrames(1, FEditor::PlayFixedDeltaSeconds));
	CHECK(NumStarted == 2);
	CHECK_FALSE(Fixture.Find("Hero").IsNull());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "The game opened its scene anew") == 1);
}

TEST_CASE("New C++ Class prepares the project for C++ code and writes the class, or says what is wrong")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	std::ofstream(Fixture.Project / "Project.json") << R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Name": "EditorGame", "StartScene": "Level.scene.json" })";
	CHECK_FALSE(Editor.GetGameplay().HasModule());
	CHECK_FALSE(Editor.CanCompile());
	Fixture.Frames(1);

	Editor.RequestNewClass();
	Fixture.Frames(2);
	CHECK(GetModalName() == "New C++ Class");
	// A name a class has already is refused in the window, which stays open, and the project stays as it was.
	ImGui::GetIO().AddInputCharactersUTF8("Actor");
	Fixture.Frames(1);
	Fixture.PressKey(ImGuiKey_Enter);
	CHECK(GetModalName() == "New C++ Class");
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "There is a class called \"Actor\" already") == 1);
	CHECK_FALSE(std::filesystem::exists(Fixture.Project / "CMakeLists.txt"));
	CHECK_FALSE(Editor.GetGameplay().HasModule());

	// The name field has the keyboard again, from the next frame on.
	Fixture.Frames(1);
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Fixture.PressKey(ImGuiKey_Backspace);
	}
	ImGui::GetIO().AddInputCharactersUTF8("Door");
	Fixture.Frames(1);
	Fixture.PressKey(ImGuiKey_Enter);
	Fixture.Frames(1);
	CHECK(GetModalName().empty());
	CHECK(std::filesystem::exists(Fixture.Project / "Source/Door.h"));
	CHECK(std::filesystem::exists(Fixture.Project / "Source/Door.cpp"));
	CHECK(std::filesystem::exists(Fixture.Project / "CMakeLists.txt"));
	CHECK(Editor.GetGameplay().HasModule());
	CHECK_FALSE(Editor.GetGameplay().IsModuleLoaded());
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Prepared the project for C++ code") == 1);
	CHECK(CountLogLines(Editor, ELogVerbosity::Log, "Created ADoor") == 1);
	const FProjectLoadResult Project = LoadProjectFile(Fixture.Project / "Project.json");
	REQUIRE(Project.bSuccess);
	CHECK(Project.Project.GameModule == "EditorGame");
	CHECK(Project.Project.StartScene == "Level.scene.json");
	// Without the engine build's settings there is no compiling; the editor does not try.
	CHECK_FALSE(Editor.CanCompile());
	CHECK_FALSE(Editor.IsCompiling());

	// The second class goes into the same module, and a file that is there already is not written over.
	CHECK(Editor.CreateClass("Health", "ActorComponent").bSuccess);
	CHECK_FALSE(Editor.CreateClass("Door", "Actor").bSuccess);
	CHECK(CountLogLines(Editor, ELogVerbosity::Error, "exists already") == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The first C++ class is not made while the game plays")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditor& Editor = *Fixture.Editor;
	std::ofstream(Fixture.Project / "Project.json") << R"({ "Format": "PolygonPounderProject", "Version": 1,
		"Name": "EditorGame" })";
	Fixture.Frames(1);
	REQUIRE(Editor.Play());
	const FClassTemplateResult Result = Editor.CreateClass("Door", "Actor");
	CHECK_FALSE(Result.bSuccess);
	CHECK(Result.Error.find("Stop playing first") != std::string::npos);
	CHECK_FALSE(std::filesystem::exists(Fixture.Project / "Source"));
	Editor.Stop();
	CHECK(Editor.CreateClass("Door", "Actor").bSuccess);
}

TEST_CASE(
	"The Place Actors panel places a clicked actor where the viewport looks, and a dragged one where it is dropped")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Editor->GetPlaceActors().SetCategory("Shapes");
	Fixture.Frames(3);
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const ImGuiWindow* Panel = ImGui::FindWindowByName(PlaceActorsPanelName);
	REQUIRE(Panel != nullptr);
	// The actors are right of the categories.
	const float Column = Panel->Pos.x + Panel->Size.x - 12.0f;
	const auto ItemId = [Panel](const char* Name) { return ImHashStr(Name, 0, ImHashStr("Shapes", 0, Panel->ID)); };
	const auto PositionOf = [&Session](FEntity Entity)
	{ return Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Entity).Position; };

	// Clicked: on the ground where the middle of the viewport looks, standing on it.
	const std::optional<glm::vec2> Cube = Fixture.FindItem(PlaceActorsPanelName, ItemId("Cube"), Column);
	REQUIRE(Cube.has_value());
	const glm::vec3 Middle = Fixture.GetPlacement(Viewport.GetImageSize() * 0.5f).Offset.World;
	Fixture.Click(*Cube);
	const FEntity Clicked = Session.GetScene().FindEntityByName("Cube");
	REQUIRE_FALSE(Clicked.IsNull());
	CHECK(Session.GetSelection() == Clicked);
	CHECK(Middle.y == 0.0f);
	CHECK(glm::length(PositionOf(Clicked) - (Middle + glm::vec3(0.0f, 0.5f, 0.0f))) < 1e-4f);

	// Dragged onto the viewport: on the ground under the mouse.
	const std::optional<glm::vec2> Sphere = Fixture.FindItem(PlaceActorsPanelName, ItemId("Sphere"), Column);
	REQUIRE(Sphere.has_value());
	const ImRect Rect = Fixture.GetViewportRect();
	// ImGui keeps the mouse on whole pixels.
	const glm::vec2 Drop =
		glm::floor(glm::vec2(Rect.Min.x + Rect.GetWidth() * 0.7f, Rect.Min.y + Rect.GetHeight() * 0.75f));
	const glm::vec3 Ground = Fixture.GetPlacement(Drop - glm::vec2(Rect.Min.x, Rect.Min.y)).Offset.World;
	Fixture.DragAndDrop(*Sphere, Drop);
	const FEntity Dropped = Session.GetScene().FindEntityByName("Sphere");
	REQUIRE_FALSE(Dropped.IsNull());
	CHECK(Session.GetSelection() == Dropped);
	CHECK(Session.GetUndoDescription() == "Place Sphere");
	CHECK(Ground.y == 0.0f);
	CHECK(glm::length(Ground - Middle) > 0.5f);
	CHECK(glm::length(PositionOf(Dropped) - (Ground + glm::vec3(0.0f, 0.5f, 0.0f))) < 1e-4f);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Prefab files dragged from the Content Browser onto the viewport are placed where they are dropped")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	std::ofstream(Fixture.Project / "Crate.prefab.json") << R"({ "Format": "PolygonPounderScene", "Version": 2,
		"Entities": [ { "Id": 0, "Name": "Crate", "Components": { "Transform": { "Position": [0, 0.5, 0] },
		"MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
	std::ofstream(Fixture.Project / "Notes.txt") << "Not a prefab";
	Fixture.Editor->GetContentBrowser().Refresh();
	Fixture.Frames(3);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const ImRect Rect = Fixture.GetViewportRect();
	// ImGui keeps the mouse on whole pixels.
	const glm::vec2 Drop =
		glm::floor(glm::vec2(Rect.Min.x + Rect.GetWidth() * 0.3f, Rect.Min.y + Rect.GetHeight() * 0.7f));

	const std::optional<glm::vec2> Crate = Fixture.FindTile("Crate.prefab.json");
	REQUIRE(Crate.has_value());
	const glm::vec3 Ground = Fixture.GetPlacement(Drop - glm::vec2(Rect.Min.x, Rect.Min.y)).Offset.World;
	Fixture.DragAndDrop(*Crate, Drop);
	const FEntity Placed = Session.GetScene().FindEntityByName("Crate");
	REQUIRE_FALSE(Placed.IsNull());
	CHECK(Session.GetSelection() == Placed);
	CHECK(glm::length(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Placed).Position -
					  (Ground + glm::vec3(0.0f, 0.5f, 0.0f))) < 1e-4f);

	// What is no prefab is not placed, and the log says why.
	const std::optional<glm::vec2> Notes = Fixture.FindTile("Notes.txt");
	REQUIRE(Notes.has_value());
	Fixture.DragAndDrop(*Notes, Drop);
	CHECK(CountLogLines(*Fixture.Editor, ELogVerbosity::Error, "Cannot place 'Notes.txt'") == 1);
	CHECK(Session.GetSelection() == Placed);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A material dragged from the Content Browser onto a mesh is the mesh's from then on")
{
	FEditorFixture Fixture;
	Fixture.ShaderCompiler = PP_SHADER_COMPILER;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	std::ofstream(Fixture.Project / "Glow.material") << R"({ "Format": "PolygonPounderMaterial", "Version": 1,
		"Shading": "Unlit", "Material": { "Inputs": { "EmissiveColor": [0, 1, 0] } }, "Nodes": [] })";
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	Fixture.Editor->GetContentBrowser().Refresh();
	Fixture.Editor->GetViewport().GetCamera().Frame(glm::vec3(0.0f), 1.0f);
	Fixture.Frames(3);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const auto GetMaterial = [&]
	{ return Session.GetScene().GetRegistry().GetComponent<FMeshRendererComponent>(Fixture.Find("Box")).MaterialId; };
	const std::optional<glm::vec2> Tile = Fixture.FindTile("Glow.material");
	REQUIRE(Tile.has_value());

	// Beside all meshes it is nobody's.
	const ImRect Rect = Fixture.GetViewportRect();
	Fixture.DragAndDrop(*Tile, glm::vec2(Rect.Max.x - 10.0f, Rect.Max.y - 10.0f));
	CHECK(GetMaterial() == InvalidMaterialId);
	CHECK_FALSE(Session.CanUndo());
	CHECK(CountLogLines(*Fixture.Editor, ELogVerbosity::Warning, "There is no mesh") == 1);

	// So that it is no double click, which opens it.
	Fixture.Frames(60);
	Fixture.DragAndDrop(*Tile, Fixture.GetViewportCenter());
	CHECK(GetMaterial() != InvalidMaterialId);
	CHECK(Fixture.Editor->GetAssets().GetAssetPath(EAssetType::Material, GetMaterial()) == "Glow.material");
	CHECK(Session.GetSelection() == Fixture.Find("Box"));
	CHECK(Session.GetUndoDescription() == "Set Material");
	Fixture.PressCtrlShortcut(ImGuiKey_Z);
	CHECK(GetMaterial() == InvalidMaterialId);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The Content Browser shows what prefabs look like, and says nothing of problems with files not used yet")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	const std::filesystem::path File = Fixture.Project / "Crate.prefab.json";
	std::ofstream(File) << R"({ "Format": "PolygonPounderScene", "Version": 2,
		"Entities": [ { "Id": 0, "Name": "Crate", "Components": {
		"MeshRenderer": { "Mesh": "builtin:Cube", "Texture": "Missing.png" } } } ] })";
	const auto GetPicture = [&Fixture, &File]
	{ return Fixture.Editor->GetThumbnails().Get("Crate.prefab.json", std::filesystem::last_write_time(File)); };
	Fixture.Editor->GetContentBrowser().Refresh();
	// Not while a button is held: it might be a drag.
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Fixture.Frames(1);
		CHECK(GetPicture() == nullptr);
	}
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
	const auto End = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (GetPicture() == nullptr && std::chrono::steady_clock::now() < End)
	{
		Fixture.Frames(1);
	}
	CHECK(GetPicture() != nullptr);
	CHECK(CountLogLines(*Fixture.Editor, ELogVerbosity::Warning, "Missing.png") == 0);

	std::string Error;
	std::vector<std::string> Warnings;
	REQUIRE_FALSE(
		Fixture.Editor->GetSession().InstantiateFile(Fixture.Project, File, NullEntity, Error, Warnings).IsNull());
	CHECK(CountLogLines(*Fixture.Editor, ELogVerbosity::Warning, "Missing.png") > 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Widgets are placed, selected and dragged on the viewport's screen, and can be hidden to reach the scene")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	REQUIRE(Fixture.Editor->OpenScene("Level.scene.json"));
	Fixture.Editor->GetPlaceActors().SetCategory("User Interface");
	Fixture.Frames(3);
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const ImGuiWindow* Panel = ImGui::FindWindowByName(PlaceActorsPanelName);
	REQUIRE(Panel != nullptr);
	const std::optional<glm::vec2> Item =
		Fixture.FindItem(PlaceActorsPanelName,
						 ImHashStr("Image", 0, ImHashStr("User Interface", 0, Panel->ID)),
						 Panel->Pos.x + Panel->Size.x - 12.0f);
	REQUIRE(Item.has_value());

	// Clicked: in the middle of the screen.
	Fixture.Click(*Item);
	FEntity Image = Session.GetScene().FindEntityByName("Image");
	REQUIRE_FALSE(Image.IsNull());
	const auto GetWidget = [&Session, &Image]() -> FWidgetComponent&
	{ return Session.GetScene().GetRegistry().GetComponent<FWidgetComponent>(Image); };
	const glm::vec2 Size = Viewport.GetImageSize();
	const float Scale = GetWidgetScale(Size);
	CHECK(glm::length(GetWidget().Position) * Scale < 1.0f);
	CHECK(Session.GetUndoDescription() == "Place Image");

	// A click selects it, and the mouse's little movements during one leave it where it is.
	const ImRect Rect = Fixture.GetViewportRect();
	const glm::vec2 Middle = glm::floor(glm::vec2(Rect.Min.x, Rect.Min.y) + Size * 0.5f);
	Session.Select(NullEntity);
	const glm::vec2 Before = GetWidget().Position;
	Fixture.Drag(ImGuiMouseButton_Left, Middle, Middle + glm::vec2(2.0f, 1.0f));
	CHECK(Session.GetSelection() == Image);
	CHECK(GetWidget().Position == Before);
	CHECK(Session.GetUndoDescription() == "Place Image");

	// A drag moves it with the mouse, as one undo step, and the gizmo is not there to be dragged instead.
	const glm::vec2 Moved(40.0f, -30.0f);
	Fixture.Drag(ImGuiMouseButton_Left, Middle, Middle + Moved);
	CHECK(glm::length(GetWidget().Position - (Before + Moved / Scale)) < 0.01f);
	CHECK_FALSE(Viewport.IsDraggingWidget());
	CHECK(Session.GetUndoDescription() == "Move Widget");
	REQUIRE(Session.Undo());
	CHECK(Session.GetUndoDescription() == "Place Image");
	Image = Session.GetScene().FindEntityByName("Image");
	CHECK(GetWidget().Position == Before);

	// F does not move the camera: there is nothing in the world to frame.
	const glm::mat4 View = Viewport.GetCamera().GetView().CameraToWorld;
	Session.Select(Image);
	Fixture.MoveMouse(Middle);
	Fixture.PressKey(ImGuiKey_F);
	CHECK(Viewport.GetCamera().GetView().CameraToWorld == View);

	// Hidden, it does not cover the box behind it.
	Viewport.SetShowWidgets(false);
	Fixture.Click(Middle);
	CHECK(Session.GetSelection() == Session.GetScene().FindEntityByName("Box"));
	Viewport.SetShowWidgets(true);
	// The box's gizmo would take the click.
	Session.Select(NullEntity);
	Fixture.Click(Middle);
	CHECK(Session.GetSelection() == Image);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Selected widgets are dragged together, and a click without a drag selects one of them")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Left = Session.CreateEntity("Left");
	const FEntity Right = Session.CreateEntity("Right");
	const FEntity Label = Session.CreateEntity("Label", Right);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	const auto AddWidget = [&Registry](FEntity Entity, const glm::vec2& Position)
	{
		FWidgetComponent& Widget = Registry.AddComponent<FWidgetComponent>(Entity);
		Widget.AnchorMin = Widget.AnchorMax = Widget.Alignment = glm::vec2(0.5f);
		Widget.Position = Position;
		Widget.Size = glm::vec2(200.0f);
		Registry.AddComponent<FImageComponent>(Entity);
	};
	AddWidget(Left, glm::vec2(-300.0f, 0.0f));
	AddWidget(Right, glm::vec2(300.0f, 0.0f));
	AddWidget(Label, glm::vec2(0.0f, 0.0f));
	const auto GetPosition = [&Registry](FEntity Entity)
	{ return Registry.GetComponent<FWidgetComponent>(Entity).Position; };
	Session.SetSelection(std::vector<FEntity>{Right, Label, Left});
	Session.Commit();
	Fixture.Frames(2);

	const float Scale = GetWidgetScale(Fixture.Editor->GetViewport().GetImageSize());
	const glm::vec2 OnLeft = glm::floor(Fixture.GetViewportCenter() - glm::vec2(300.0f * Scale, 0.0f));
	const glm::vec2 Moved(30.0f, 20.0f);
	Fixture.Drag(ImGuiMouseButton_Left, OnLeft, OnLeft + Moved);
	CHECK(glm::length(GetPosition(Left) - (glm::vec2(-300.0f, 0.0f) + Moved / Scale)) < 0.01f);
	CHECK(glm::length(GetPosition(Right) - (glm::vec2(300.0f, 0.0f) + Moved / Scale)) < 0.01f);
	// It moves with the one it is on.
	CHECK(GetPosition(Label) == glm::vec2(0.0f));
	CHECK(Session.GetSelectedEntities().size() == 3);
	CHECK(Session.GetUndoDescription() == "Move Widget");

	Fixture.Click(OnLeft + Moved);
	CHECK(Session.GetSelectedEntities() == std::vector<FEntity>{Left});
	CHECK(Session.GetUndoDescription() == "Move Widget");
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The nav mesh shows over the scene with P, or while its box is selected, and follows the scene")
{
	FEditorFixture Fixture;
	Fixture.bFakeNavigation = true;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const FEntity Bounds = Session.CreateEntity("Bounds");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	Registry.AddComponent<FNavMeshBoundsComponent>(Bounds).Size = glm::vec3(4.0f);
	Session.Select(NullEntity);
	Viewport.GetCamera().Frame(glm::vec3(0.0f), 3.0f);

	// Without a light and a sky there is only the clear colour, and what the nav mesh makes of it.
	const auto IsGreenAt = [&](const glm::vec3& Point)
	{
		const glm::vec2 Pixel = Fixture.ToScreen(Point) - Viewport.GetImageOrigin();
		std::vector<uint8> Pixels;
		REQUIRE(Fixture.Device->ReadbackTexture(Viewport.GetSceneTexture(), Pixels));
		const FPixel Color = GetPixel(Pixels,
									  static_cast<uint32>(Viewport.GetImageSize().x),
									  static_cast<uint32>(Pixel.x),
									  static_cast<uint32>(Pixel.y));
		return Color.G > Color.R + 40 && Color.G > Color.B + 20;
	};
	const glm::vec3 Inside(1.0f, 0.1f, 0.5f);
	const glm::vec3 Outside(2.5f, 0.1f, 0.5f);
	Fixture.Frames(3);
	CHECK_FALSE(IsGreenAt(Inside));
	// Nothing is made that nobody looks at.
	CHECK(Fixture.Navigation->NumUpdates == 0);

	// P, with the mouse over the viewport.
	Fixture.MoveMouse(Fixture.GetViewportCenter());
	Fixture.PressKey(ImGuiKey_P);
	CHECK(Viewport.IsShowingNavMesh());
	Fixture.Frames(1);
	CHECK(IsGreenAt(Inside));
	CHECK_FALSE(IsGreenAt(Outside));

	// It moves with its box.
	Registry.GetComponent<FTransformComponent>(Bounds).Position.x = 2.0f;
	Fixture.Frames(1);
	CHECK(IsGreenAt(Outside));
	CHECK_FALSE(IsGreenAt(glm::vec3(-1.0f, 0.1f, 0.5f)));

	// Not through the scene's camera, which shows the game.
	Viewport.SetUseSceneCamera(true);
	const int32 NumUpdates = Fixture.Navigation->NumUpdates;
	Fixture.Frames(2);
	CHECK(Fixture.Navigation->NumUpdates == NumUpdates);
	Viewport.SetUseSceneCamera(false);

	Fixture.PressKey(ImGuiKey_P);
	CHECK_FALSE(Viewport.IsShowingNavMesh());
	Fixture.Frames(1);
	CHECK_FALSE(IsGreenAt(Outside));

	// Selecting the box shows what it does, also with the button off.
	Session.Select(Bounds);
	Fixture.Frames(2);
	CHECK(IsGreenAt(Outside));

	// Without a box there is nothing to show, but a message.
	Session.DestroyEntity(Bounds);
	Viewport.SetShowNavMesh(true);
	Fixture.Frames(2);
	CHECK_FALSE(IsGreenAt(Outside));
	CHECK_FALSE(Fixture.Navigation->HasNavMesh());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("P does nothing in an editor without navigation")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	Fixture.Frames(3);
	Fixture.MoveMouse(Fixture.GetViewportCenter());
	Fixture.PressKey(ImGuiKey_P);
	CHECK_FALSE(Fixture.Editor->GetViewport().IsShowingNavMesh());
	CHECK(Fixture.Editor->GetNavigation() == nullptr);
}

TEST_CASE("What is dragged onto another entity in the Outliner keeps its place in the world")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Character = Session.CreateEntity("Character");
	const FEntity Tag = Session.CreateEntity("Tag");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	Registry.GetComponent<FTransformComponent>(Character).Position = glm::vec3(3.0f, 1.0f, -2.0f);
	Registry.GetComponent<FTransformComponent>(Tag).Position = glm::vec3(3.0f, 2.5f, -2.0f);
	Fixture.Frames(3);

	const ImGuiWindow* Outliner = ImGui::FindWindowByName(OutlinerPanelName);
	REQUIRE(Outliner != nullptr);
	const auto FindRow = [&](FEntity Entity)
	{
		const int32 Index = static_cast<int32>(Entity.Index);
		const int32 Generation = static_cast<int32>(Entity.Generation);
		const ImGuiID Rows = ImHashStr("Entities", 0, Outliner->ID);
		const ImGuiID Id = ImHashData(&Generation, sizeof(Generation), ImHashData(&Index, sizeof(Index), Rows));
		return Fixture.FindItem(OutlinerPanelName, ImHashStr("##Entity", 0, Id), Outliner->Pos.x + 60.0f);
	};
	const std::optional<glm::vec2> From = FindRow(Tag);
	const std::optional<glm::vec2> To = FindRow(Character);
	REQUIRE(From.has_value());
	REQUIRE(To.has_value());
	Fixture.DragAndDrop(*From, *To);
	Fixture.Frames(1);
	CHECK(Session.GetScene().GetParent(Tag) == Character);
	const glm::vec3 Position = Registry.GetComponent<FTransformComponent>(Tag).Position;
	CHECK(glm::distance(Position, glm::vec3(0.0f, 1.5f, 0.0f)) < 1e-5f);
	CHECK(Session.GetUndoDescription() == "Reparent");
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A widget in the world is selected with a click and has the gizmo, not the mouse, to move it")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const FEntity Tag = Session.CreateEntity("Tag");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	FWidgetComponent Widget;
	Widget.Space = EWidgetSpace::World;
	Widget.Alignment = glm::vec2(0.5f, 1.0f);
	Widget.Size = glm::vec2(300.0f, 200.0f);
	Registry.AddComponent<FWidgetComponent>(Tag, Widget);
	Registry.AddComponent<FImageComponent>(Tag);
	const glm::vec3 Place(1.0f, 2.0f, 3.0f);
	Registry.GetComponent<FTransformComponent>(Tag).Position = Place;
	Session.Select(Tag);

	// F puts it into the middle of the view, where its feet are then.
	Fixture.Frames(2);
	const ImRect Rect = Fixture.GetViewportRect();
	const glm::vec2 Middle = glm::floor(glm::vec2(Rect.Min.x, Rect.Min.y) + Viewport.GetImageSize() * 0.5f);
	Fixture.MoveMouse(Middle);
	Fixture.PressKey(ImGuiKey_F);
	const glm::mat4 Camera = Viewport.GetCamera().GetView().CameraToWorld;
	const glm::vec3 ToTag = glm::normalize(Place - glm::vec3(Camera[3]));
	CHECK(glm::dot(ToTag, -glm::vec3(Camera[2])) > 0.9999f);

	// Dragging from the widget itself selects it and moves nothing.
	Session.Select(NullEntity);
	const glm::vec2 OnWidget = Middle - glm::vec2(0.0f, 12.0f);
	Fixture.Drag(ImGuiMouseButton_Left, OnWidget, OnWidget + glm::vec2(60.0f, -40.0f));
	CHECK(Session.GetSelection() == Tag);
	CHECK(Registry.GetComponent<FWidgetComponent>(Tag).Position == glm::vec2(0.0f));
	CHECK(Registry.GetComponent<FTransformComponent>(Tag).Position == Place);

	// The gizmo at its feet does: the square between its axes moves it across the view.
	Fixture.Drag(ImGuiMouseButton_Left, Middle, Middle + glm::vec2(60.0f, -40.0f));
	CHECK(glm::distance(Registry.GetComponent<FTransformComponent>(Tag).Position, Place) > 0.05f);
	CHECK(Registry.GetComponent<FWidgetComponent>(Tag).Position == glm::vec2(0.0f));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Particle systems play in the viewport, change nothing in the scene, and begin anew when the game plays")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	const FEntity Entity = Session.CreateEntity("Fountain");
	Session.AddComponent(Entity, *Fixture.Editor->GetTypes().FindComponentType("ParticleSystem"));
	Session.Commit();
	const std::string Undo = Session.GetUndoDescription();
	const auto GetSystem = [&]() -> const FParticleSystemComponent&
	{
		const FScene& Scene = Session.GetScene();
		return Scene.GetRegistry().GetComponent<FParticleSystemComponent>(Scene.FindEntityByName("Fountain"));
	};
	Session.Select(NullEntity);
	Fixture.Frames(30);
	CHECK(GetSystem().NumParticles == 15);
	CHECK(Fixture.Editor->GetRenderer().GetStats().NumParticles > 0);
	CHECK(Session.GetUndoDescription() == Undo);

	// What plays is what the game's systems play, not the editor.
	Fixture.Editor->Play();
	REQUIRE(Fixture.Editor->IsPlaying());
	const int32 NumBefore = GetSystem().NumParticles;
	Fixture.Frames(30);
	CHECK(GetSystem().NumParticles == NumBefore);
	Fixture.Editor->Stop();
	Fixture.Frames(6);
	CHECK(GetSystem().NumParticles == 3);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Lights have icons in the viewport, which select them, and the selected one shows what it shines on")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	const FEntity Lamp = Session.CreateEntity("Lamp");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	Registry.AddComponent<FPointLightComponent>(Lamp).AttenuationRadius = 1.0f;
	const glm::vec3 Place(1.0f, 2.0f, 3.0f);
	Registry.GetComponent<FTransformComponent>(Lamp).Position = Place;
	Session.Select(Lamp);
	Fixture.Frames(2);

	// F puts it into the middle of the view.
	const ImRect Rect = Fixture.GetViewportRect();
	const glm::vec2 Middle = glm::floor(glm::vec2(Rect.Min.x, Rect.Min.y) + Viewport.GetImageSize() * 0.5f);
	Fixture.MoveMouse(Middle);
	Fixture.PressKey(ImGuiKey_F);
	const auto CountLines = [&]
	{
		// The frame's own pixels: the lines are over the scene's image, in ImGui's drawing.
		std::vector<uint8> Pixels;
		REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Pixels));
		size_t Count = 0;
		for (uint32 Y = static_cast<uint32>(Rect.Min.y); Y < static_cast<uint32>(Rect.Max.y); ++Y)
		{
			for (uint32 X = static_cast<uint32>(Rect.Min.x); X < static_cast<uint32>(Rect.Max.x); ++X)
			{
				const FPixel Pixel = GetPixel(Pixels, Width, X, Y);
				Count += Pixel.B > 150 && Pixel.B > Pixel.R + 30 && Pixel.G > Pixel.R + 10 ? 1 : 0;
			}
		}
		return Count;
	};
	Fixture.MoveMouse(glm::vec2(2.0f));
	Fixture.Frames(2);
	const size_t NumSelected = CountLines();
	Session.Select(NullEntity);
	Fixture.Frames(2);
	CHECK(NumSelected > CountLines() + 300);

	// A click on the icon selects the lamp, beside it nothing.
	Fixture.Click(Middle);
	CHECK(Session.GetSelection() == Lamp);
	Fixture.Click(Middle + glm::vec2(100.0f, 60.0f));
	CHECK(Session.GetSelection().IsNull());

	// Not through the scene's camera, whose view is the game's.
	Registry.AddComponent<FCameraComponent>(Session.CreateEntity("Camera"));
	Viewport.SetUseSceneCamera(true);
	Session.Select(NullEntity);
	Fixture.Frames(2);
	// The toolbar is blue too.
	const size_t NumOther = CountLines();
	Session.Select(Lamp);
	Fixture.Frames(2);
	CHECK(CountLines() == NumOther);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The mouse sculpts the ground in the viewport, one step for each stroke")
{
	REQUIRE_EDITOR_FIXTURE(Fixture);
	FEditorSession& Session = Fixture.Editor->GetSession();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	FLandscapeSculptor& Sculptor = Fixture.Editor->GetLandscapeSculptor();
	std::string Error;
	const FEntity Ground = CreateLandscape(
		Session, Fixture.Editor->GetAssets(), "Ground", FLandscape::MakeFlat({1, 1, 1.0f}), glm::vec3(0.0f), Error);
	REQUIRE_MESSAGE(!Ground.IsNull(), Error);
	Viewport.GetCamera().Frame(glm::vec3(0.0f), 20.0f);
	Fixture.Frames(3);
	ImGui::SetWindowFocus(LandscapePanelName);
	Fixture.Frames(3);
	const glm::vec2 Middle = Viewport.GetImageOrigin() + Viewport.GetImageSize() * 0.5f;
	const auto GetHeight = [&Session] { return *GetLandscapeOf(Session, FindLandscapeEntity(Session))->GetHeight({}); };

	// Without a tool, the mouse selects.
	Fixture.Click(Middle);
	CHECK(GetHeight() == 0.0f);
	CHECK(Session.GetSelection() == Ground);

	Sculptor.bActive = true;
	// Little, or the hill would grow towards the camera and the mouse would point at its side.
	Sculptor.Speed = 12.0f;
	Sculptor.SetRadius(5.0f);
	Session.Select(NullEntity);
	Fixture.MoveMouse(Middle);
	Fixture.SetButton(ImGuiMouseButton_Left, true);
	CHECK(Viewport.IsSculpting());
	Fixture.Frames(4);
	CHECK(Session.HasUncommittedChanges());
	Fixture.SetButton(ImGuiMouseButton_Left, false);
	Fixture.Frames(1);
	CHECK_FALSE(Viewport.IsSculpting());
	CHECK_FALSE(Session.HasUncommittedChanges());
	const float Raised = GetHeight();
	CHECK(Raised > 0.5f);
	CHECK(Session.GetSelection().IsNull());
	CHECK(Session.GetUndoDescription() == "Sculpt Landscape");

	// Shift digs, the brackets change the brush, and Escape gives the mouse back.
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
	Fixture.Frames(1);
	Fixture.Click(Middle);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
	Fixture.Frames(1);
	CHECK(GetHeight() < Raised);
	Fixture.PressKey(ImGuiKey_RightBracket);
	CHECK(Sculptor.Brush.Radius == doctest::Approx(5.75f));
	Fixture.PressKey(ImGuiKey_LeftBracket);
	CHECK(Sculptor.Brush.Radius == doctest::Approx(5.0f));
	CHECK(Session.Undo());
	CHECK(GetHeight() == doctest::Approx(Raised));
	CHECK(Session.Undo());
	CHECK(GetHeight() == 0.0f);
	Fixture.PressKey(ImGuiKey_Escape);
	CHECK_FALSE(Sculptor.bActive);

	// Nor does it dig while another panel is in front.
	Sculptor.bActive = true;
	ImGui::SetWindowFocus(PlaceActorsPanelName);
	Fixture.Frames(3);
	CHECK_FALSE(Sculptor.bActive);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
