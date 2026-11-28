#include "../Graphics/GraphicsTestUtils.h"

#include "Core/Components.h"
#include "Editor/Editor.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <fstream>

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
		}
	}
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
