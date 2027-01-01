#include "Core/AssetManager.h"
#include "Core/EngineTypes.h"
#include "Core/ImageIO.h"
#include "Core/LandscapeLibrary.h"
#include "Core/PhysicsTypes.h"
#include "Editor/LandscapeEditing.h"
#include "Editor/LandscapePanel.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace
{
/** A session in a project that has landscapes, without a renderer. */
struct FGroundEditor
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_landscape_editing";
	FTypeRegistry Types;
	FLandscapeLibrary Library;
	FAssetManager Assets{Root};
	FEditorSession Session{MakeTypes(), &Assets};
	std::string Error;

	FGroundEditor()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		RegisterLandscapeAssets(Assets, Library);
		Session.SetLandscapes(Library);
	}

	~FGroundEditor()
	{
		std::error_code Ignored;
		std::filesystem::remove_all(Root, Ignored);
	}

	FGroundEditor(const FGroundEditor&) = delete;
	FGroundEditor& operator=(const FGroundEditor&) = delete;

	const FTypeRegistry& MakeTypes()
	{
		RegisterEngineTypes(Types);
		return Types;
	}

	FEntity Create(const glm::vec3& Position = glm::vec3(0.0f))
	{
		const FEntity Entity =
			CreateLandscape(Session, Assets, "Hills", FLandscape::MakeFlat({2, 2, 1.0f}), Position, Error);
		REQUIRE_MESSAGE(!Entity.IsNull(), Error);
		return Entity;
	}

	/** The height of the scene's ground in its own space. */
	float GetHeight(const glm::vec2& Place = glm::vec2(0.0f)) const
	{
		const std::shared_ptr<const FLandscape> Ground = GetLandscapeOf(Session, FindLandscapeEntity(Session));
		REQUIRE(Ground != nullptr);
		return Ground->GetHeight(Place).value();
	}

	void Raise(float Amount)
	{
		const FEntity Entity = FindLandscapeEntity(Session);
		FLandscapeBrush Brush;
		Brush.Amount = Amount;
		REQUIRE_MESSAGE(ChangeLandscapeOf(Session,
										  Assets,
										  Entity,
										  ApplyLandscapeBrush(*GetLandscapeOf(Session, Entity), Brush, glm::vec2(0.0f)),
										  "Raise",
										  Error),
						Error);
		Session.Commit();
	}

	/** The height in a file as somebody else reads it. */
	float GetHeightInFile(const char* Reference) const
	{
		std::ifstream Stream(Root / Reference, std::ios::binary);
		const std::vector<char> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
		std::string ReadError;
		const std::shared_ptr<const FLandscape> Ground =
			ReadLandscape(std::span(reinterpret_cast<const uint8*>(Bytes.data()), Bytes.size()), ReadError);
		REQUIRE_MESSAGE(Ground != nullptr, ReadError);
		return Ground->GetHeight(glm::vec2(0.0f)).value();
	}

	std::string GetReference() const
	{
		return Assets.GetAssetPath(EAssetType::Landscape,
								   Session.GetScene()
									   .GetRegistry()
									   .GetComponent<FLandscapeComponent>(FindLandscapeEntity(Session))
									   .LandscapeId);
	}
};

constexpr glm::vec3 Down(0.0f, -1.0f, 0.0f);
} // namespace

TEST_CASE("New ground is solid, has a file of its own, and is one step to undo")
{
	FGroundEditor Editor;
	const FEntity Entity = Editor.Create(glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(Editor.Session.GetSelection() == Entity);
	CHECK(Editor.GetReference() == "Landscapes/Hills.landscape");
	const FRegistry& Registry = Editor.Session.GetScene().GetRegistry();
	CHECK(Registry.GetComponent<FTransformComponent>(Entity).Position == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(GetColliderLandscape(Registry, Entity) == Registry.GetComponent<FLandscapeComponent>(Entity).LandscapeId);

	// The next one of the name does not take the file of the first.
	Editor.Create();
	CHECK(Editor.GetReference() == "Landscapes/Hills2.landscape");
	CHECK(Editor.Session.Undo());
	CHECK(Editor.Session.Undo());
	CHECK(FindLandscapeEntity(Editor.Session).IsNull());
	CHECK_FALSE(Editor.Session.Undo());
	CHECK(Editor.Session.Redo());
	CHECK(Editor.GetReference() == "Landscapes/Hills.landscape");
}

TEST_CASE("Names that no file can have are left out of the landscape's file")
{
	FGroundEditor Editor;
	const auto Create = [&Editor](const char* Name)
	{
		CreateLandscape(
			Editor.Session, Editor.Assets, Name, FLandscape::MakeFlat({1, 1, 1.0f}), glm::vec3(0.0f), Editor.Error);
		return Editor.GetReference();
	};
	CHECK(Create("../My: Hills?") == "Landscapes/MyHills.landscape");
	CHECK(Create("...") == "Landscapes/Landscape.landscape");
}

TEST_CASE("Changed ground is undone, done again, and written when the scene is saved")
{
	FGroundEditor Editor;
	Editor.Create();
	const char* const File = "Landscapes/Hills.landscape";
	REQUIRE(Editor.Session.SaveSceneAs(Editor.Root / "Level.scene.json"));
	CHECK_FALSE(Editor.Session.IsModified());
	Editor.Raise(3.0f);
	Editor.Raise(2.0f);
	CHECK(Editor.Session.IsModified());
	CHECK(Editor.GetHeight() == doctest::Approx(5.0f));
	CHECK(Editor.GetHeightInFile(File) == 0.0f);

	CHECK(Editor.Session.Undo());
	CHECK(Editor.GetHeight() == doctest::Approx(3.0f));
	REQUIRE(Editor.Session.SaveScene());
	CHECK_FALSE(Editor.Session.IsModified());
	CHECK(Editor.GetHeightInFile(File) == doctest::Approx(3.0f));

	CHECK(Editor.Session.Undo());
	CHECK(Editor.GetHeight() == 0.0f);
	// The file is not as the scene has it now.
	CHECK(Editor.Session.IsModified());
	CHECK(Editor.Session.Redo());
	CHECK_FALSE(Editor.Session.IsModified());
	CHECK(Editor.Session.Redo());
	CHECK(Editor.GetHeight() == doctest::Approx(5.0f));
	CHECK(Editor.Session.GetUndoDescription() == "Raise");
}

TEST_CASE("Ground that was not saved is as in its file once another scene is opened")
{
	FGroundEditor Editor;
	Editor.Create();
	REQUIRE(Editor.Session.SaveSceneAs(Editor.Root / "Level.scene.json"));
	Editor.Raise(3.0f);
	std::vector<std::string> Warnings;

	// One that cannot be opened changes nothing.
	CHECK_FALSE(Editor.Session.OpenScene(Editor.Root / "None.scene.json", Editor.Error, Warnings));
	CHECK(Editor.GetHeight() == doctest::Approx(3.0f));
	REQUIRE(Editor.Session.OpenScene(Editor.Root / "Level.scene.json", Editor.Error, Warnings));
	CHECK(Warnings.empty());
	CHECK(Editor.GetHeight() == 0.0f);

	// Not committed yet, either.
	FLandscapeBrush Brush;
	const FEntity Entity = FindLandscapeEntity(Editor.Session);
	REQUIRE(ChangeLandscapeOf(Editor.Session,
							  Editor.Assets,
							  Entity,
							  ApplyLandscapeBrush(*GetLandscapeOf(Editor.Session, Entity), Brush, glm::vec2(0.0f)),
							  "Raise",
							  Editor.Error));
	Editor.Session.NewScene();
	CHECK(Editor.Library.GetModified().empty());
	CHECK_FALSE(Editor.Session.IsModified());
}

TEST_CASE("The engine's own landscape stays flat: who changes it gets a file")
{
	FGroundEditor Editor;
	const FEntity First = Editor.Session.CreateEntity("Ground");
	FRegistry& Registry = Editor.Session.GetScene().GetRegistry();
	const FLandscapeId Builtin = Editor.Assets.Find(EAssetType::Landscape, "builtin:Landscape");
	Registry.AddComponent<FLandscapeComponent>(First).LandscapeId = Builtin;
	Editor.Session.MarkModified("Setup");
	Editor.Session.Commit();
	Editor.Raise(4.0f);
	CHECK(Editor.GetReference() == "Landscapes/Ground.landscape");
	CHECK(Editor.GetHeight() == doctest::Approx(4.0f));
	CHECK(Editor.Library.Find(Builtin)->GetHeight(glm::vec2(0.0f)) == 0.0f);
	CHECK(Editor.Session.Undo());
	CHECK(Editor.GetReference() == "builtin:Landscape");
	CHECK(Editor.GetHeight() == 0.0f);
	CHECK(Editor.Session.Redo());
	CHECK(Editor.GetHeight() == doctest::Approx(4.0f));
}

TEST_CASE("The ground stays as it is while the scene plays, and without a place to write to")
{
	FGroundEditor Editor;
	const FEntity Entity = Editor.Create();
	const std::shared_ptr<const FLandscape> Other = FLandscape::MakeFlat({1, 1, 1.0f});
	REQUIRE(Editor.Session.BeginPlay());
	CHECK_FALSE(ChangeLandscapeOf(Editor.Session, Editor.Assets, Entity, Other, "Edit", Editor.Error));
	CHECK(Editor.Error.find("plays") != std::string::npos);
	CHECK(CreateLandscape(Editor.Session, Editor.Assets, "More", Other, glm::vec3(0.0f), Editor.Error).IsNull());
	FLandscapeSculptor Sculptor;
	Sculptor.bActive = true;
	CHECK_FALSE(Sculptor.IsUsable(Editor.Session));
	REQUIRE(Editor.Session.EndPlay());
	CHECK(Sculptor.IsUsable(Editor.Session));

	const FEntity Empty = Editor.Session.CreateEntity("Empty");
	CHECK_FALSE(ChangeLandscapeOf(Editor.Session, Editor.Assets, Empty, Other, "Edit", Editor.Error));

	// A file where the folder should be.
	std::filesystem::remove_all(Editor.Root / "Landscapes");
	std::ofstream(Editor.Root / "Landscapes") << "no folder";
	Editor.Error.clear();
	CHECK(CreateLandscape(Editor.Session, Editor.Assets, "More", Other, glm::vec3(0.0f), Editor.Error).IsNull());
	CHECK(Editor.Error.find("cannot be written") != std::string::npos);
	Editor.Session.Select(FindLandscapeEntity(Editor.Session));
	Editor.Raise(1.0f);
	CHECK_FALSE(Editor.Session.SaveSceneAs(Editor.Root / "Level.scene.json"));
	CHECK(Editor.Session.IsModified());
}

TEST_CASE("Brushes in the world fit ground that is moved, turned and scaled")
{
	FGroundEditor Editor;
	const FEntity Entity = Editor.Create();
	FTransformComponent& Transform = Editor.Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = glm::vec3(100.0f, 10.0f, 0.0f);
	Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Transform.Scale = glm::vec3(2.0f, 5.0f, 2.0f);
	const glm::mat4 World = Editor.Session.GetScene().GetWorldMatrix(Entity);
	const glm::vec2 Local = ToLandscapeSpace(World, glm::vec2(100.0f, -20.0f));
	CHECK(Local.x == doctest::Approx(10.0f));
	CHECK(Local.y == doctest::Approx(0.0f).epsilon(0.001));

	FLandscapeBrush Brush;
	Brush.Tool = ELandscapeTool::Flatten;
	Brush.Radius = 8.0f;
	Brush.Height = 20.0f;
	Brush.EndHeight = 35.0f;
	FLandscapeBrush Fitted = ToLandscapeSpace(World, Brush);
	CHECK(Fitted.Radius == doctest::Approx(4.0f));
	CHECK(Fitted.Height == doctest::Approx(2.0f));
	CHECK(Fitted.EndHeight.value() == doctest::Approx(5.0f));
	CHECK(Fitted.Amount == 1.0f);
	Brush.Tool = ELandscapeTool::Raise;
	CHECK(ToLandscapeSpace(World, Brush).Amount == doctest::Approx(0.2f));
}

TEST_CASE("The mouse raises the ground as long as it is held, as much at any frame rate")
{
	const auto Sculpt = [](int32 FramesPerSecond, ELandscapeTool Tool, bool bOpposite)
	{
		FGroundEditor Editor;
		Editor.Create();
		Editor.Raise(1.0f);
		FLandscapeSculptor Sculptor;
		Sculptor.bActive = true;
		Sculptor.Brush.Tool = Tool;
		Sculptor.Brush.Layer = 1;
		Sculptor.Speed = 4.0f;
		Sculptor.PointAt(Editor.Session, glm::vec3(0.0f, 50.0f, 0.0f), Down);
		for (int32 Frame = 0; Frame < FramesPerSecond; ++Frame)
		{
			REQUIRE(Sculptor.Stroke(
				Editor.Session, Editor.Assets, 1.0f / static_cast<float>(FramesPerSecond), bOpposite, Editor.Error));
		}
		Sculptor.EndStroke();
		CHECK(Editor.Session.HasUncommittedChanges());
		Editor.Session.Commit();
		const float Height = Editor.GetHeight();
		// All of it is one step.
		CHECK(Editor.Session.GetUndoDescription() ==
			  (Tool == ELandscapeTool::Paint ? "Paint Landscape" : "Sculpt Landscape"));
		CHECK(Editor.Session.Undo());
		CHECK(Editor.GetHeight() == doctest::Approx(1.0f));
		return Height;
	};
	CHECK(Sculpt(60, ELandscapeTool::Raise, false) == doctest::Approx(5.0f));
	CHECK(Sculpt(10, ELandscapeTool::Raise, false) == doctest::Approx(5.0f));
	CHECK(Sculpt(10, ELandscapeTool::Raise, true) == doctest::Approx(-3.0f));
	CHECK(Sculpt(10, ELandscapeTool::Lower, false) == doctest::Approx(-3.0f));
	CHECK(Sculpt(10, ELandscapeTool::Lower, true) == doctest::Approx(5.0f));
	CHECK(Sculpt(60, ELandscapeTool::Smooth, false) < 0.999f);
	Sculpt(10, ELandscapeTool::Paint, false);
}

TEST_CASE("A stroke leaves no gaps where the mouse was fast, and waits beside the ground")
{
	FGroundEditor Editor;
	Editor.Create();
	FLandscapeSculptor Sculptor;
	Sculptor.bActive = true;
	Sculptor.SetRadius(3.0f);
	const auto StrokeAt = [&](float X)
	{
		Sculptor.PointAt(Editor.Session, glm::vec3(X, 50.0f, 0.0f), Down);
		REQUIRE(Sculptor.Stroke(Editor.Session, Editor.Assets, 0.1f, false, Editor.Error));
	};
	StrokeAt(-40.0f);
	StrokeAt(-10.0f);
	CHECK(Editor.GetHeight(glm::vec2(-25.0f, 0.0f)) > 0.1f);
	// From beside the ground to where it comes back there is no line.
	StrokeAt(1000.0f);
	CHECK(Sculptor.GetOutline(Editor.Session).empty());
	StrokeAt(40.0f);
	CHECK(Editor.GetHeight(glm::vec2(15.0f, 0.0f)) == 0.0f);
	CHECK(Editor.GetHeight(glm::vec2(40.0f, 0.0f)) > 0.1f);
	// A new stroke does not begin where the last one ended.
	Sculptor.EndStroke();
	StrokeAt(0.0f);
	CHECK(Editor.GetHeight(glm::vec2(20.0f, 0.0f)) == 0.0f);

	// The edge of the brush lies on the ground, with the part of it where it is at its strongest.
	const std::vector<FWorldLine> Outline = Sculptor.GetOutline(Editor.Session);
	REQUIRE(Outline.size() == 128);
	CHECK(glm::length(glm::vec2(Outline[0].From.x, Outline[0].From.z)) == doctest::Approx(3.0f));
	CHECK_FALSE(Outline[0].bFaint);
	CHECK(Outline[127].bFaint);
	CHECK(glm::length(glm::vec2(Outline[127].To.x, Outline[127].To.z)) == doctest::Approx(1.5f));
	CHECK(Outline[127].To.y > 0.1f);
}

TEST_CASE("Flatten keeps to the height where a stroke began")
{
	FGroundEditor Editor;
	Editor.Create();
	Editor.Raise(6.0f);
	FLandscapeSculptor Sculptor;
	Sculptor.bActive = true;
	Sculptor.Brush.Tool = ELandscapeTool::Flatten;
	Sculptor.Strength = 1.0f;
	Sculptor.SetRadius(4.0f);
	for (const float X : {0.0f, 20.0f, 40.0f})
	{
		Sculptor.PointAt(Editor.Session, glm::vec3(X, 50.0f, 0.0f), Down);
		REQUIRE(Sculptor.Stroke(Editor.Session, Editor.Assets, 0.1f, false, Editor.Error));
	}
	CHECK(Editor.GetHeight(glm::vec2(30.0f, 0.0f)) == doctest::Approx(6.0f));
	Sculptor.EndStroke();
	Sculptor.PointAt(Editor.Session, glm::vec3(0.0f, 50.0f, 40.0f), Down);
	REQUIRE(Sculptor.Stroke(Editor.Session, Editor.Assets, 0.1f, false, Editor.Error));
	CHECK(Editor.GetHeight(glm::vec2(0.0f, 40.0f)) == 0.0f);

	Sculptor.SetRadius(1e9f);
	CHECK(Sculptor.Brush.Radius == 500.0f);
	Sculptor.SetRadius(0.0f);
	CHECK(Sculptor.Brush.Radius == 0.5f);
}

TEST_CASE("The Landscape panel makes ground, chooses tools, and sets the heights of a picture")
{
	FGroundEditor Editor;
	FHeadlessImGui Ui;
	FLandscapePanel Panel;
	FLandscapeSculptor Sculptor;
	const auto Frames = [&](int32 Count)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			Ui.Frame(
				[&]
				{
					ImGui::SetNextWindowSize(ImVec2(300.0f, 900.0f));
					Panel.Draw(Editor.Session, Editor.Assets, Sculptor);
				});
		}
	};
	const auto Press = [&](ImGuiID Seed, const char* Name)
	{
		ImGui::ActivateItemByID(ImHashStr(Name, 0, Seed));
		Frames(3);
	};
	Frames(2);
	const ImGuiWindow* const Window = ImGui::FindWindowByName(LandscapePanelName);
	REQUIRE(Window != nullptr);

	Press(Window->ID, "Create");
	REQUIRE(Editor.GetReference() == "Landscapes/Landscape.landscape");
	CHECK(GetLandscapeOf(Editor.Session, FindLandscapeEntity(Editor.Session))->GetSize() == FLandscapeSize{});

	// The tools are in a table of their own.
	const ImGuiID Table = ImHashStr("Tools", 0, Window->ID);
	Press(Table, "Paint");
	CHECK(Sculptor.bActive);
	CHECK(Sculptor.Brush.Tool == ELandscapeTool::Paint);
	const int Second = 1;
	Press(ImHashData(&Second, sizeof(Second), Window->ID), "Layer 2");
	CHECK(Sculptor.Brush.Layer == 1);
	Press(Table, "Noise");
	CHECK(Sculptor.Brush.Tool == ELandscapeTool::Noise);
	Press(Window->ID, "Other Hills");
	CHECK(Sculptor.Brush.Seed == 1);
	Press(Window->ID, "Select");
	CHECK_FALSE(Sculptor.bActive);

	// Dark on the left and light on the right.
	FImageData Picture;
	Picture.Width = 2;
	Picture.Height = 1;
	Picture.Pixels = {0, 0, 0, 255, 255, 255, 255, 255};
	REQUIRE(SavePng((Editor.Root / "Heights.png").string(), Picture));
	Press(Window->ID, "Heights from a Picture");
	Press(Window->ID, "##Heightmap");
	REQUIRE(ImGui::GetIO().WantTextInput);
	ImGui::GetIO().AddInputCharactersUTF8("Heights.png");
	Frames(2);
	Press(Window->ID, "Set Heights");
	CHECK(Editor.GetHeight(glm::vec2(-256.0f, 0.0f)) == doctest::Approx(0.0f));
	CHECK(Editor.GetHeight(glm::vec2(256.0f, 0.0f)) == doctest::Approx(100.0f));
	CHECK(Editor.Session.GetUndoDescription() == "Import Heights");

	// Clicks select again when the tools are out of sight.
	Press(Table, "Raise");
	REQUIRE(Sculptor.bActive);
	ImGui::SetWindowCollapsed(LandscapePanelName, true);
	Frames(2);
	CHECK_FALSE(Sculptor.bActive);
}

TEST_CASE("Pictures without heights say so")
{
	FGroundEditor Editor;
	std::ofstream(Editor.Root / "Notes.txt") << "not a picture";
	const std::shared_ptr<const FLandscape> Ground = FLandscape::MakeFlat({1, 1, 1.0f});
	CHECK(ReadHeightmap(*Ground, Editor.Root / "Notes.txt", 0.0f, 1.0f, Editor.Error) == nullptr);
	CHECK(Editor.Error.find("has no heights") != std::string::npos);
	CHECK(ReadHeightmap(*Ground, Editor.Root / "None.png", 0.0f, 1.0f, Editor.Error) == nullptr);
	CHECK(Editor.Error.find("cannot be read") != std::string::npos);
}
