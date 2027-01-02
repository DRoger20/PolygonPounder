#include "../Graphics/GraphicsTestUtils.h"

#include "Core/Json.h"
#include "Editor/Editor.h"
#include "Editor/MaterialEditor.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace
{
constexpr uint32 Width = 1280;
constexpr uint32 Height = 800;

/** A surface that only shines, in the colour that is its parameter Glow. */
constexpr const char* Glow = R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Shading": "Unlit",
	"Material": { "Position": [400, 0], "Inputs": { "EmissiveColor": "1.RGB" } },
	"Nodes": [ { "Id": 1, "Type": "VectorParameter", "Name": "Glow", "Value": [1, 0, 0, 1] } ] })";
constexpr const char* GlowChild = R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Parent": "Glow.material" })";

/** An editor with a shader compiler, on a project with a material, a child of it, and a box that has the child. */
struct FMaterialEditorFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FEditor> Editor;
	nvrhi::TextureHandle Target;
	std::filesystem::path Project = std::filesystem::temp_directory_path() / "pp_material_editor";

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		std::filesystem::remove_all(Project);
		std::filesystem::create_directories(Project);
		std::ofstream(Project / "Glow.material") << Glow;
		std::ofstream(Project / "Child.material") << GlowChild;
		std::ofstream(Project / "Level.scene.json") << R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Id": 0, "Name": "Box", "Components": {
				"MeshRenderer": { "Mesh": "builtin:Cube", "Material": "Child.material" } } },
			{ "Id": 1, "Name": "Plain", "Components": {
				"Transform": { "Position": [3, 0, 0] }, "MeshRenderer": { "Mesh": "builtin:Cube" } } } ] })";
		FEditorDesc Desc;
		Desc.ProjectRoot = Project;
		Desc.TargetFormat = nvrhi::Format::RGBA8_UNORM;
		Desc.GameBuild.ShaderCompiler = PP_SHADER_COMPILER;
		Editor = FEditor::Create(*Device, nullptr, Desc);
		REQUIRE(Editor != nullptr);
		Target = Device->CreateRenderTarget(Width, Height, Desc.TargetFormat, "EditorTest");
		REQUIRE(Target);
		REQUIRE(Editor->OpenScene("Level.scene.json"));
		Frames(2);
		return true;
	}

	~FMaterialEditorFixture()
	{
		Editor.reset();
		std::error_code Error;
		std::filesystem::remove_all(Project, Error);
	}

	FMaterialEditorFixture() = default;
	FMaterialEditorFixture(const FMaterialEditorFixture&) = delete;
	FMaterialEditorFixture& operator=(const FMaterialEditorFixture&) = delete;

	void Frames(int32 Count)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			Editor->Frame(1.0 / 60.0, Target);
			Device->EndOffscreenFrame();
		}
	}

	/** Frames until the preview shows what is edited. */
	void Settle()
	{
		Frames(1);
		GetWindow().FinishCompiling();
		Frames(2);
	}

	FMaterialEditor& GetWindow() { return Editor->GetMaterialEditor(); }
	FMaterialGraph& GetGraph() { return std::get<FMaterialGraph>(GetWindow().GetDocument()); }

	/** The colour in the middle of an image of ours. */
	FPixel ReadMiddle(nvrhi::ITexture* Image)
	{
		REQUIRE(Image != nullptr);
		std::vector<uint8> Pixels;
		REQUIRE(Device->ReadbackTexture(Image, Pixels));
		const nvrhi::TextureDesc& Desc = Image->getDesc();
		const size_t Offset = (static_cast<size_t>(Desc.height / 2) * Desc.width + Desc.width / 2) * 4;
		return FPixel{Pixels[Offset], Pixels[Offset + 1], Pixels[Offset + 2], Pixels[Offset + 3]};
	}

	/** Presses a button of the window, or of its popup, by its label. */
	void Press(const char* Window, const char* Label)
	{
		const ImGuiWindow* const Found = ImGui::FindWindowByName(Window);
		REQUIRE(Found != nullptr);
		ImGui::ActivateItemByID(ImHashStr(Label, 0, Found->ID));
		Frames(3);
	}

	void PressShortcut(ImGuiKey Key)
	{
		ImGuiIO& Io = ImGui::GetIO();
		const ImGuiKey Modifier = Io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
		Io.AddKeyEvent(Modifier, true);
		Io.AddKeyEvent(Key, true);
		Frames(2);
		Io.AddKeyEvent(Key, false);
		Io.AddKeyEvent(Modifier, false);
		Frames(2);
	}

	std::string ReadFile(const char* Name) const
	{
		std::ifstream File(Project / Name);
		return std::string(std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>());
	}
};

#define REQUIRE_MATERIAL_EDITOR(Name)                                                                                  \
	FMaterialEditorFixture Name;                                                                                       \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

/** Whether a pixel is nearly only red, green or blue (0, 1, 2). */
bool IsColor(const FPixel& Pixel, int32 Channel)
{
	const int32 Values[] = {Pixel.R, Pixel.G, Pixel.B};
	return Values[Channel] > 150 && Values[(Channel + 1) % 3] < 60 && Values[(Channel + 2) % 3] < 60;
}
} // namespace

TEST_CASE("The Material Editor shows a graph on a ball, and what is changed in it")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	FMaterialEditor& Window = Fixture.GetWindow();
	CHECK_FALSE(Window.IsOpen());
	REQUIRE(Fixture.Editor->OpenAsset("Glow.material"));
	Fixture.Settle();
	CHECK(Window.IsOpen());
	CHECK(Window.GetReference() == "Glow.material");
	CHECK_FALSE(Window.IsModified());
	CHECK(Window.GetProblems().empty());
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 0));
	CHECK(Window.GetCanvas().FindTitle(1).has_value());
	CHECK(Window.GetCanvas().FindPin({0, "EmissiveColor", false}).has_value());

	Fixture.GetGraph().FindNode(1)->SetProperty("Value", glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
	Fixture.Settle();
	CHECK(Window.IsModified());
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 1));

	// What does not fit together is said at its node, and the last material that did stays.
	std::string Error;
	const uint32 Sample = Fixture.GetGraph().AddNode(*FindMaterialNodeType("AppendVector"), {0.0f, 200.0f});
	REQUIRE(Fixture.GetGraph().Connect(1, "RGBA", Sample, "A", Error));
	REQUIRE(Fixture.GetGraph().Connect(1, "RGBA", Sample, "B", Error));
	REQUIRE(Fixture.GetGraph().Connect(Sample, "", 0, "EmissiveColor", Error));
	Fixture.Settle();
	REQUIRE_FALSE(Window.GetProblems().empty());
	CHECK(Window.GetProblems().front().Node == Sample);
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 1));

	// The window's history is its own: the scene has none.
	Fixture.Frames(2);
	Fixture.PressShortcut(ImGuiKey_Z);
	CHECK(Fixture.GetGraph().FindNode(Sample) == nullptr);
	Fixture.PressShortcut(ImGuiKey_Z);
	CHECK_FALSE(Window.IsModified());
	Fixture.Settle();
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 0));
	CHECK_FALSE(Fixture.Editor->GetSession().CanUndo());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Saving a material changes the meshes of the scene that have it or a child of it")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	FMaterialEditor& Window = Fixture.GetWindow();
	REQUIRE(Fixture.Editor->OpenAsset("Glow.material"));
	Fixture.Settle();
	FViewportPanel& Viewport = Fixture.Editor->GetViewport();
	Viewport.GetCamera().Frame(glm::vec3(0.0f), 1.0f);
	Fixture.Frames(1);
	CHECK(IsColor(Fixture.ReadMiddle(Viewport.GetSceneTexture()), 0));

	Fixture.GetGraph().FindNode(1)->SetProperty("Value", glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
	Fixture.Frames(1);
	CHECK(IsColor(Fixture.ReadMiddle(Viewport.GetSceneTexture()), 0));
	Fixture.PressShortcut(ImGuiKey_S);
	CHECK_FALSE(Window.IsModified());
	CHECK(IsColor(Fixture.ReadMiddle(Viewport.GetSceneTexture()), 2));
	CHECK(Fixture.ReadFile("Glow.material").find("VectorParameter") != std::string::npos);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A child material has its parent's parameters, and its own values for some")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	FMaterialEditor& Window = Fixture.GetWindow();
	REQUIRE(Fixture.Editor->OpenAsset("Child.material"));
	Fixture.Settle();
	CHECK(Window.GetError().empty());
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 0));
	FMaterialChild& Child = std::get<FMaterialChild>(Window.GetDocument());
	Child.Parameters["Glow"] = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	Fixture.Settle();
	CHECK(IsColor(Fixture.ReadMiddle(Window.GetPreview().GetImage()), 1));
	CHECK(Window.Save());
	std::vector<std::string> Warnings;
	std::string Error;
	CHECK(LoadMaterialDocument(Fixture.Project / "Child.material", Warnings, Error) == Window.GetDocument());

	// A parent that is not there is said, and nothing breaks.
	std::get<FMaterialChild>(Window.GetDocument()).Parent = "Gone.material";
	Fixture.Settle();
	CHECK_FALSE(Window.GetError().empty());
	// Nor is a material a child of itself.
	std::get<FMaterialChild>(Window.GetDocument()).Parent = "Child.material";
	Fixture.Settle();
	CHECK_FALSE(Window.GetError().empty());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The Material Editor asks before changes are lost")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	FMaterialEditor& Window = Fixture.GetWindow();
	REQUIRE(Fixture.Editor->OpenAsset("Glow.material"));
	Fixture.Settle();
	Fixture.GetGraph().AlphaCutoff = 0.75f;
	Fixture.Frames(2);

	// Opening another one waits for the answer.
	Fixture.Editor->OpenAsset("Child.material");
	Fixture.Frames(2);
	CHECK(Window.GetReference() == "Glow.material");
	Fixture.Press("Material Editor: Unsaved Changes", "Cancel");
	CHECK(Window.GetReference() == "Glow.material");
	CHECK(Window.IsModified());
	Fixture.Editor->OpenAsset("Child.material");
	Fixture.Frames(2);
	Fixture.Press("Material Editor: Unsaved Changes", "Save");
	CHECK(Window.GetReference() == "Child.material");
	CHECK(Fixture.ReadFile("Glow.material").find("0.75") != std::string::npos);

	// So does quitting, which names the file.
	std::get<FMaterialChild>(Window.GetDocument()).Parameters["Glow"] = glm::vec4(0.5f);
	Fixture.Frames(2);
	Fixture.Editor->RequestQuit();
	Fixture.Frames(2);
	CHECK_FALSE(Fixture.Editor->WantsToQuit());
	Fixture.Press("Unsaved Changes", "Save");
	CHECK(Fixture.Editor->WantsToQuit());
	CHECK_FALSE(Window.IsModified());
	CHECK(Fixture.ReadFile("Child.material").find("0.5") != std::string::npos);
}

TEST_CASE("The Material Editor takes files that change on disk, unless it has changes of its own")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	FMaterialEditor& Window = Fixture.GetWindow();
	REQUIRE(Fixture.Editor->OpenAsset("Glow.material"));
	Fixture.Settle();
	const std::filesystem::path File = Fixture.Project / "Glow.material";
	const auto Change = [&File](const char* From, const char* To)
	{
		std::string Text = Glow;
		Text.replace(Text.find(From), std::string(From).size(), To);
		std::ofstream(File) << Text;
		std::filesystem::last_write_time(File, std::filesystem::last_write_time(File) + std::chrono::seconds(5));
	};
	Change("[1, 0, 0, 1]", "[0, 0, 1, 1]");
	// Two looks at it, a second apart.
	Fixture.Frames(150);
	CHECK(Fixture.GetGraph().FindNode(1)->GetNumbers("Value") == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
	CHECK_FALSE(Window.IsModified());

	Fixture.GetGraph().bTwoSided = true;
	std::ofstream(File) << "{";
	std::filesystem::last_write_time(File, std::filesystem::last_write_time(File) + std::chrono::seconds(50));
	Fixture.Frames(150);
	CHECK(Fixture.GetGraph().bTwoSided);
	CHECK(Window.IsModified());
	CHECK(Window.Save());
	CHECK(Fixture.ReadFile("Glow.material").find("TwoSided") != std::string::npos);
}

TEST_CASE("New materials and children are made and opened")
{
	REQUIRE_MATERIAL_EDITOR(Fixture);
	REQUIRE(Fixture.Editor->CreateAsset("New.material"));
	Fixture.Settle();
	CHECK(Fixture.GetWindow().GetReference() == "New.material");
	CHECK(Fixture.GetWindow().GetProblems().empty());
	CHECK(Fixture.GetWindow().GetPreview().HasMaterial());
	REQUIRE(Fixture.Editor->CreateAsset("NewChild.material", "New.material"));
	Fixture.Settle();
	CHECK(std::get<FMaterialChild>(Fixture.GetWindow().GetDocument()).Parent == "New.material");
	CHECK_FALSE(Fixture.Editor->CreateAsset("No/Such/Folder.material"));
	CHECK_FALSE(Fixture.Editor->OpenAsset("Level.scene.json"));
	CHECK(Fixture.GetWindow().GetReference() == "NewChild.material");

	// One that cannot be read leaves the window as it is.
	std::ofstream(Fixture.Project / "Broken.material") << "{";
	Fixture.Editor->OpenAsset("Broken.material");
	Fixture.Frames(1);
	CHECK(Fixture.GetWindow().GetReference() == "NewChild.material");
	Fixture.GetWindow().Close();
	Fixture.Frames(1);
	CHECK_FALSE(Fixture.GetWindow().IsOpen());
	CHECK_FALSE(Fixture.GetWindow().GetPreview().HasMaterial());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
