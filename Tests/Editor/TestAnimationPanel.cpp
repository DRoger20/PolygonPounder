#include "../AnimatedFbx.h"
#include "Core/AnimationAssets.h"
#include "Core/AnimationEvents.h"
#include "Core/EngineTypes.h"
#include "Editor/AnimationPanel.h"
#include "Editor/Timeline.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

// The Animation panel: what it shows, its preview, and the events that the mouse sets on its timeline.

namespace
{
struct FAnimationPanelFixture
{
	FAnimationPanelFixture()
		: Root(std::filesystem::temp_directory_path() / "PolygonPounderAnimationPanel"), Assets(ResetFolder(Root))
	{
		std::ofstream(Root / "Pole.fbx", std::ios::binary) << MakePoleFbx();
		RegisterEngineTypes(Types);
		RegisterAnimationAssets(Assets, Library);
		Session = std::make_unique<FEditorSession>(Types, &Assets);
		Model = Session->CreateEntity("Pole");
		FAnimationPlayerComponent& Player =
			Session->GetScene().GetRegistry().AddComponent<FAnimationPlayerComponent>(Model);
		Player.SkeletonId = Assets.Load(EAssetType::Skeleton, "Pole.fbx");
		Player.AnimationId = Assets.Load(EAssetType::Animation, "Pole.fbx#Slide");
		Session->Select(Model);
		Frame();
	}

	~FAnimationPanelFixture() { std::filesystem::remove_all(Root); }

	static std::filesystem::path ResetFolder(const std::filesystem::path& Folder)
	{
		std::filesystem::remove_all(Folder);
		std::filesystem::create_directories(Folder);
		return Folder;
	}

	void Frame(double Seconds = 0.0)
	{
		Ui.Frame(
			[this, Seconds]
			{
				ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
				ImGui::SetNextWindowSize(ImVec2(900.0f, 200.0f));
				Panel.Draw(*Session, Assets, Library, bGamePlays, Seconds);
			});
	}

	void Press(const char* Item)
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(AnimationPanelName);
		ImGui::ActivateItemByID(ImHashStr(Item, 0, Window->ID));
		Frame();
		Frame();
	}

	/** The screen's place of a time on the row of the times, or below on that of the events. */
	ImVec2 GetPlace(float Time, bool bEvents) const
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(AnimationPanelName);
		FTimeline Timeline;
		Timeline.Left = Window->WorkRect.Min.x + 8.0f;
		Timeline.Width = Window->WorkRect.GetWidth() - 90.0f;
		// One row of buttons above it.
		const float Row = ImGui::GetFrameHeight();
		const float Top = Window->WorkRect.Min.y + ImGui::GetFrameHeightWithSpacing();
		return ImVec2(Timeline.GetX(Time), Top + (bEvents ? Row * 1.6f + 2.0f : Row * 0.5f));
	}

	void MoveMouse(const ImVec2& Place)
	{
		ImGui::GetIO().AddMousePosEvent(Place.x, Place.y);
		Frame();
	}

	void SetButton(bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, bDown);
		Frame();
	}

	void Drag(const ImVec2& From, const ImVec2& To)
	{
		MoveMouse(From);
		SetButton(true);
		MoveMouse(To);
		SetButton(false);
		Frame();
	}

	std::vector<FAnimationEvent> GetSaved() const { return LoadAnimationEvents(Root / "Pole.fbx").value()["Slide"]; }

	FAnimationPlayerComponent& GetPlayer()
	{
		return Session->GetScene().GetRegistry().GetComponent<FAnimationPlayerComponent>(Model);
	}

	float GetPoleX()
	{
		Panel.UpdatePoses(Session->GetScene(), Library);
		return (*GetPlayer().Pose.FindBone("Base"))[3].x;
	}

	FHeadlessImGui Ui;
	FTypeRegistry Types;
	FAnimationLibrary Library;
	std::filesystem::path Root;
	FAssetManager Assets;
	std::unique_ptr<FEditorSession> Session;
	FAnimationPanel Panel;
	FEntity Model;
	bool bGamePlays = false;
};
} // namespace

TEST_CASE("A timeline knows which pixel is which time, and how far apart its numbers are")
{
	FTimeline Timeline;
	Timeline.Left = 100.0f;
	Timeline.Width = 400.0f;
	Timeline.Start = 1.0f;
	Timeline.End = 3.0f;
	CHECK(Timeline.GetX(1.0f) == 100.0f);
	CHECK(Timeline.GetX(2.0f) == 300.0f);
	CHECK(Timeline.GetTime(300.0f) == 2.0f);
	CHECK(Timeline.GetTime(0.0f) == 1.0f);
	CHECK(Timeline.GetTime(1000.0f) == 3.0f);
	// 64 pixels are 0.32 s.
	CHECK(GetTimelineStep(Timeline, 64.0f) == doctest::Approx(0.5f));
	CHECK(GetTimelineStep(Timeline, 40.0f) == doctest::Approx(0.2f));
	Timeline.End = 1000.0f;
	CHECK(GetTimelineStep(Timeline, 64.0f) == doctest::Approx(200.0f));
}

TEST_CASE("The Animation panel shows an animation at any time without changing the scene")
{
	FAnimationPanelFixture Fixture;
	CHECK_FALSE(Fixture.Panel.IsPreviewing());
	const float AtStart = Fixture.GetPoleX();
	const bool bModified = Fixture.Session->IsModified();

	// The mouse on the times goes there.
	Fixture.MoveMouse(Fixture.GetPlace(0.5f, false));
	Fixture.SetButton(true);
	Fixture.SetButton(false);
	CHECK(Fixture.Panel.IsPreviewing());
	const float AtHalf = Fixture.GetPoleX();
	CHECK(AtHalf == doctest::Approx(AtStart + 1.0f).epsilon(0.02));
	CHECK(Fixture.GetPlayer().Position == 0.0f);
	CHECK(Fixture.Session->IsModified() == bModified);

	// It plays, in a loop.
	Fixture.Press("Play##Preview");
	Fixture.Frame(0.25);
	CHECK(Fixture.GetPoleX() == doctest::Approx(AtStart + 1.5f).epsilon(0.02));
	Fixture.Frame(0.5);
	CHECK(Fixture.GetPoleX() == doctest::Approx(AtStart + 0.5f).epsilon(0.04));
	Fixture.Press("Pause##Preview");
	Fixture.Frame(0.25);
	CHECK(Fixture.GetPoleX() == doctest::Approx(AtStart + 0.5f).epsilon(0.04));
	Fixture.Press("Reset##Preview");
	CHECK_FALSE(Fixture.Panel.IsPreviewing());
	CHECK(Fixture.GetPoleX() == doctest::Approx(AtStart));

	// Selecting something else ends it, and so does a game.
	Fixture.Press("Play##Preview");
	CHECK(Fixture.Panel.IsPreviewing());
	Fixture.bGamePlays = true;
	Fixture.Frame();
	CHECK_FALSE(Fixture.Panel.IsPreviewing());
	Fixture.bGamePlays = false;
	Fixture.Press("Play##Preview");
	Fixture.Session->Select(Fixture.Session->CreateEntity("Other"));
	Fixture.Frame();
	CHECK_FALSE(Fixture.Panel.IsPreviewing());
	Fixture.Session->Select(NullEntity);
	Fixture.Frame();
}

TEST_CASE("The Animation panel adds, moves, renames and deletes events, and saves them")
{
	FAnimationPanelFixture Fixture;
	Fixture.MoveMouse(Fixture.GetPlace(0.25f, false));
	Fixture.SetButton(true);
	Fixture.SetButton(false);
	Fixture.Press("Add Event");
	std::vector<FAnimationEvent> Saved = Fixture.GetSaved();
	REQUIRE(Saved.size() == 1);
	CHECK(Saved[0].Name == "Event");
	CHECK(Saved[0].Time == doctest::Approx(0.25f).epsilon(0.02));
	CHECK(Fixture.Library.FindAnimation(Fixture.GetPlayer().AnimationId)->Events.size() == 1);

	// It is selected, so its name can be typed.
	Fixture.Press("##EventName");
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Super, ImGui::GetIO().ConfigMacOSXBehaviors);
	ImGui::GetIO().AddKeyEvent(ImGuiKey_A, true);
	Fixture.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_A, false);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Super, false);
	Fixture.Frame();
	ImGui::GetIO().AddInputCharactersUTF8("Step");
	Fixture.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
	Fixture.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
	Fixture.Frame();
	REQUIRE(Fixture.GetSaved().size() == 1);
	CHECK(Fixture.GetSaved()[0].Name == "Step");

	// Another one, of the same name, is dragged to a later time.
	Fixture.MoveMouse(Fixture.GetPlace(0.5f, false));
	Fixture.SetButton(true);
	Fixture.SetButton(false);
	Fixture.Press("Add Event");
	REQUIRE(Fixture.GetSaved().size() == 2);
	CHECK(Fixture.GetSaved()[1].Name == "Step");
	Fixture.Drag(Fixture.GetPlace(0.5f, true), Fixture.GetPlace(0.75f, true));
	Saved = Fixture.GetSaved();
	REQUIRE(Saved.size() == 2);
	CHECK(Saved[0].Time == doctest::Approx(0.25f).epsilon(0.02));
	CHECK(Saved[1].Time == doctest::Approx(0.75f).epsilon(0.02));
	// The scene has nothing of this.
	CHECK(Fixture.GetPlayer().Position == 0.0f);

	// A click selects one, and the button deletes it. Without events there is no file.
	Fixture.MoveMouse(Fixture.GetPlace(0.25f, true));
	Fixture.SetButton(true);
	Fixture.SetButton(false);
	Fixture.Press("Delete Event");
	Saved = Fixture.GetSaved();
	REQUIRE(Saved.size() == 1);
	CHECK(Saved[0].Time == doctest::Approx(0.75f).epsilon(0.02));
	Fixture.MoveMouse(Fixture.GetPlace(0.75f, true));
	Fixture.SetButton(true);
	Fixture.SetButton(false);
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
	Fixture.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
	Fixture.Frame();
	CHECK_FALSE(std::filesystem::exists(Fixture.Root / "Pole.fbx.events.json"));
}

TEST_CASE("The Animation panel shows a layer's animation where there is one")
{
	FAnimationPanelFixture Fixture;
	FRegistry& Registry = Fixture.Session->GetScene().GetRegistry();
	const FEntity Arms = Fixture.Session->CreateEntity("Arms", Fixture.Model);
	FAnimationLayerComponent& Layer = Registry.AddComponent<FAnimationLayerComponent>(Arms);
	Layer.AnimationId = Fixture.Assets.Load(EAssetType::Animation, "Pole.fbx#Bend");
	Fixture.Session->Select(Arms);
	Fixture.Frame();
	Fixture.Press("Add Event");
	CHECK(LoadAnimationEvents(Fixture.Root / "Pole.fbx").value()["Bend"].size() == 1);
	Fixture.Press("Play##Preview");
	Fixture.Frame(0.25);
	Fixture.Panel.UpdatePoses(Fixture.Session->GetScene(), Fixture.Library);
	CHECK(Registry.GetComponent<FAnimationLayerComponent>(Arms).Position == 0.0f);
	// What is below a model shows the model's.
	Fixture.Session->Select(Fixture.Session->CreateEntity("Hat", Fixture.Model));
	Fixture.Frame();
	Fixture.Press("Add Event");
	CHECK(Fixture.GetSaved().size() == 1);
}
