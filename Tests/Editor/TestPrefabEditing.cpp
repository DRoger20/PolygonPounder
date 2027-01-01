#include "HeadlessImGui.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Json.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace
{
/** An editor's session in a project folder of its own. */
struct FPrefabSessionFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_prefab_editing";
	FTypeRegistry Types;
	FAssetManager Assets{Root};
	FEditorSession Session{MakeTypes(), &Assets};
	std::string Error;
	std::vector<std::string> Warnings;

	FPrefabSessionFixture()
	{
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		Assets.Register(EAssetType::Mesh, "builtin:Cube", 5);
	}

	~FPrefabSessionFixture()
	{
		std::error_code Ignored;
		std::filesystem::remove_all(Root, Ignored);
	}

	FPrefabSessionFixture(const FPrefabSessionFixture&) = delete;
	FPrefabSessionFixture& operator=(const FPrefabSessionFixture&) = delete;

	const FTypeRegistry& MakeTypes()
	{
		RegisterEngineTypes(Types);
		return Types;
	}

	std::filesystem::path GetFile(const char* Name) const { return Root / "Prefabs" / Name; }

	FEntity Instantiate(const char* Name)
	{
		Error.clear();
		return Session.InstantiateFile(Root, GetFile(Name), NullEntity, Error, Warnings);
	}

	/** Makes a lamp with a bulb that shines, and its prefab. */
	FEntity MakeLamp()
	{
		const FEntity Lamp = Session.CreateEntity("Lamp");
		const FEntity Bulb = Session.CreateEntity("Bulb", Lamp);
		FRegistry& Registry = Session.GetScene().GetRegistry();
		Registry.AddComponent<FPointLightComponent>(Bulb).Intensity = 3.0f;
		Registry.GetComponent<FTransformComponent>(Lamp).Position = glm::vec3(5.0f, 1.0f, 5.0f);
		Session.MarkModified("Setup");
		REQUIRE_MESSAGE(Session.SavePrefab(Lamp, GetFile("Lamp.prefab.json"), Error), Error);
		return Lamp;
	}

	FEntity Find(const std::string& Name, FEntity Below = NullEntity) const
	{
		const FScene& Scene = Session.GetScene();
		for (const FEntity Entity : Scene.GetSubtrees(Scene.GetRoots()))
		{
			if (Scene.GetRegistry().GetComponent<FNameComponent>(Entity).Name == Name &&
				(Below.IsNull() || Scene.IsAncestorOf(Below, Entity)))
			{
				return Entity;
			}
		}
		return NullEntity;
	}

	/** How bright the bulb of each lamp in the scene is, in the order of the lamps. */
	std::vector<float> GetBulbs()
	{
		std::vector<float> Intensities;
		const FScene& Scene = Session.GetScene();
		for (const FEntity Entity : Scene.GetSubtrees(Scene.GetRoots()))
		{
			if (const FPointLightComponent* Light = Scene.GetRegistry().FindComponent<FPointLightComponent>(Entity))
			{
				Intensities.push_back(Light->Intensity);
			}
		}
		return Intensities;
	}

	void SetBulb(FEntity Lamp, float Intensity)
	{
		Session.GetScene()
			.GetRegistry()
			.GetComponent<FPointLightComponent>(Session.GetScene().GetChildren(Lamp).front())
			.Intensity = Intensity;
		Session.MarkModified("Edit PointLight");
	}

	/** Changes a prefab as another program would, with a later time however fast the test is. */
	template <typename F>
	void Edit(const char* Name, F&& Change)
	{
		const std::filesystem::path File = GetFile(Name);
		const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File);
		std::optional<FJson> Document = LoadJsonFile(File);
		REQUIRE(Document.has_value());
		Change(*Document);
		REQUIRE(SaveJsonFile(File, *Document));
		std::filesystem::last_write_time(File, Time + std::chrono::seconds(2));
	}

	float GetBulbInFile(const char* Name) const
	{
		const std::optional<FJson> Document = LoadJsonFile(GetFile(Name));
		REQUIRE(Document.has_value());
		return (*Document)["Entities"][1]["Components"]["PointLight"]["Intensity"].get<float>();
	}
};
} // namespace

TEST_CASE_FIXTURE(FPrefabSessionFixture, "Saving a prefab links the entity to it, and undo takes the link away")
{
	const FEntity Lamp = MakeLamp();
	CHECK(Session.GetUndoDescription() == "Create Prefab");
	CHECK(Session.GetPrefab(Lamp) == "Prefabs/Lamp.prefab.json");
	CHECK(Session.GetPrefabInstance(Find("Bulb")) == Lamp);
	CHECK(Session.GetPrefabChanges(Find("Bulb")).empty());

	// The scene has it as one entity.
	REQUIRE(Session.SaveSceneAs(Root / "Main.scene.json"));
	const std::optional<FJson> Saved = LoadJsonFile(Root / "Main.scene.json");
	REQUIRE(Saved.has_value());
	REQUIRE((*Saved)["Entities"].size() == 1);
	CHECK((*Saved)["Entities"][0]["Prefab"] == "Prefabs/Lamp.prefab.json");

	REQUIRE(Session.Undo());
	CHECK(Session.GetPrefab(Find("Lamp")).empty());
	CHECK(GetBulbs() == std::vector<float>{3.0f});
	CHECK(std::filesystem::exists(GetFile("Lamp.prefab.json")));
	REQUIRE(Session.Redo());
	CHECK(Session.GetPrefab(Find("Lamp")) == "Prefabs/Lamp.prefab.json");

	// Outside of the project there is no link, and no step.
	const std::string Description = Session.GetUndoDescription();
	const std::filesystem::path Outside = std::filesystem::temp_directory_path() / "pp_outside.prefab.json";
	REQUIRE(Session.SavePrefab(Find("Bulb"), Outside, Error));
	std::filesystem::remove(Outside);
	CHECK(Session.GetUndoDescription() == Description);
}

TEST_CASE_FIXTURE(FPrefabSessionFixture,
				  "Applying an instance changes the prefab and the other instances, and can be undone")
{
	MakeLamp();
	const FEntity Second = Instantiate("Lamp.prefab.json");
	REQUIRE_MESSAGE(!Second.IsNull(), Error);
	const FEntity Third = Instantiate("Lamp.prefab.json");
	SetBulb(Third, 7.0f);
	SetBulb(Second, 20.0f);
	const FEntity Shade = Session.CreateEntity("Shade", Second);
	Session.RenameEntity(Second, "Second");
	Session.Select(Shade);
	CHECK(Session.GetPrefabInstance(Shade).IsNull());

	FEntity Instance;
	REQUIRE_MESSAGE(Session.ApplyPrefab(Second, Error, &Instance), Error);
	CHECK(Session.GetUndoDescription() == "Apply to Prefab");
	CHECK(Instance == Find("Second"));
	// The third has a bulb of its own, and all have a shade.
	CHECK(GetBulbs() == std::vector<float>{20.0f, 20.0f, 7.0f});
	CHECK(Session.GetScene().GetRegistry().Num() == 9);
	CHECK(Session.GetSelection() == Find("Shade", Instance));
	CHECK(Session.GetPrefabInstance(Session.GetSelection()) == Instance);
	CHECK(Session.GetPrefabChanges(Session.GetScene().GetChildren(Instance).front()).empty());
	CHECK(GetBulbInFile("Lamp.prefab.json") == 20.0f);
	// Its name and its place are not the prefab's.
	const std::optional<FJson> Prefab = LoadJsonFile(GetFile("Lamp.prefab.json"));
	CHECK((*Prefab)["Entities"][0]["Name"] == "Lamp");
	CHECK((*Prefab)["Entities"][0]["Components"]["Transform"]["Position"] == FJson::array({0.0f, 1.0f, 0.0f}));
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Find("Lamp")).Position.x == 5.0f);

	REQUIRE(Session.Undo());
	CHECK(GetBulbs() == std::vector<float>{3.0f, 20.0f, 7.0f});
	CHECK(Session.GetScene().GetRegistry().Num() == 7);
	CHECK(GetBulbInFile("Lamp.prefab.json") == 3.0f);
	REQUIRE(Session.Redo());
	CHECK(GetBulbs() == std::vector<float>{20.0f, 20.0f, 7.0f});
	CHECK(GetBulbInFile("Lamp.prefab.json") == 20.0f);

	// What somebody else did to the file since is not undone.
	Edit("Lamp.prefab.json",
		 [](FJson& Document) { Document["Entities"][1]["Components"]["PointLight"]["Intensity"] = 90.0f; });
	REQUIRE(Session.Undo());
	CHECK(GetBulbInFile("Lamp.prefab.json") == 90.0f);

	// What was deleted from an instance is gone from all.
	CHECK_FALSE(Session.ApplyPrefab(Session.CreateEntity("Alone"), Error));
	CHECK(Error.find("no instance") != std::string::npos);
	Session.RefreshPrefabs();
	CHECK(GetBulbs() == std::vector<float>{90.0f, 20.0f, 7.0f});
	Session.DestroyEntity(Find("Bulb", Find("Lamp")));
	REQUIRE(Session.ApplyPrefab(Find("Lamp"), Error));
	const std::optional<FJson> Without = LoadJsonFile(GetFile("Lamp.prefab.json"));
	REQUIRE((*Without)["Entities"].size() == 2);
	CHECK((*Without)["Entities"][1]["Name"] == "Shade");
	CHECK(GetBulbs().empty());
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "Instances are made as their prefab again, as a whole or by property")
{
	MakeLamp();
	const FEntity Lamp = Instantiate("Lamp.prefab.json");
	FScene& Scene = Session.GetScene();
	const FEntity Bulb = Scene.GetChildren(Lamp).front();
	SetBulb(Lamp, 9.0f);
	Scene.GetRegistry().GetComponent<FPointLightComponent>(Bulb).AttenuationRadius = 2.0f;
	Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Bulb).MeshId = 5;
	Session.MarkModified("Edit");
	const FJson Changes = Session.GetPrefabChanges(Bulb);
	CHECK(Changes["Components"]["PointLight"].size() == 2);
	CHECK(Changes["Components"].contains("MeshRenderer"));

	// One property, which leaves the rest.
	REQUIRE(Session.RevertToPrefab(Bulb, "PointLight", "Intensity"));
	CHECK(Session.GetUndoDescription() == "Revert Intensity");
	CHECK(Scene.GetRegistry().GetComponent<FPointLightComponent>(Bulb).Intensity == 3.0f);
	CHECK(Scene.GetRegistry().GetComponent<FPointLightComponent>(Bulb).AttenuationRadius == 2.0f);
	// A component that the prefab does not have, and one that it has.
	REQUIRE(Session.RevertToPrefab(Bulb, "MeshRenderer"));
	CHECK_FALSE(Scene.GetRegistry().HasComponent<FMeshRendererComponent>(Bulb));
	Session.RemoveComponent(Bulb, *Types.FindComponentType("PointLight"));
	CHECK(Session.GetPrefabChanges(Bulb)["RemovedComponents"] == FJson::array({"PointLight"}));
	REQUIRE(Session.RevertToPrefab(Bulb, "PointLight"));
	CHECK(Scene.GetRegistry().GetComponent<FPointLightComponent>(Bulb).Intensity == 3.0f);
	CHECK(Session.GetPrefabChanges(Bulb).empty());
	CHECK_FALSE(Session.RevertToPrefab(Bulb, "PointLight", "Colour"));
	CHECK_FALSE(Session.RevertToPrefab(Bulb, "Nothing"));
	CHECK_FALSE(Session.RevertToPrefab(Session.CreateEntity("Alone"), "Transform", "Scale"));

	// The whole, with what was added, but where it is.
	SetBulb(Lamp, 9.0f);
	Session.RenameEntity(Lamp, "Mine");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Lamp).Position.x = 4.0f;
	Scene.GetRegistry().GetComponent<FTransformComponent>(Lamp).Scale.x = 4.0f;
	Session.MarkModified("Edit");
	Session.CreateEntity("Added", Lamp);
	FEntity Reverted;
	REQUIRE(Session.RevertPrefab(Lamp, &Reverted));
	CHECK(Reverted == Find("Mine"));
	CHECK(Find("Added").IsNull());
	CHECK(GetBulbs() == std::vector<float>{3.0f, 3.0f});
	const FTransformComponent& Transform = Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Reverted);
	CHECK(Transform.Position.x == 4.0f);
	CHECK(Transform.Scale.x == 1.0f);
	REQUIRE(Session.Undo());
	CHECK(GetBulbs() == std::vector<float>{3.0f, 9.0f});
	CHECK_FALSE(Find("Added").IsNull());
	CHECK_FALSE(Session.RevertPrefab(Find("Alone")));
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "An instance without its link does not follow the prefab any more")
{
	MakeLamp();
	Instantiate("Lamp.prefab.json");
	REQUIRE(Session.BreakPrefabLink(Find("Bulb")));
	CHECK(Session.GetUndoDescription() == "Break Prefab Link");
	CHECK_FALSE(Session.BreakPrefabLink(Find("Bulb")));
	Edit("Lamp.prefab.json",
		 [](FJson& Document) { Document["Entities"][1]["Components"]["PointLight"]["Intensity"] = 8.0f; });

	CHECK(Session.GetUndoDescription() == "Break Prefab Link");
	REQUIRE(Session.RefreshPrefabs());
	CHECK(GetBulbs() == std::vector<float>{3.0f, 8.0f});
	// Following is no step, and there is nothing to save for it.
	CHECK(Session.GetUndoDescription() == "Break Prefab Link");
	CHECK_FALSE(Session.RefreshPrefabs());
	REQUIRE(Session.Undo());
	CHECK(GetBulbs() == std::vector<float>{8.0f, 8.0f});
}

TEST_CASE_FIXTURE(FPrefabSessionFixture,
				  "Changed prefab files reach the open scene between steps, and never while it plays")
{
	MakeLamp();
	const FEntity Lamp = Instantiate("Lamp.prefab.json");
	REQUIRE(Session.SaveSceneAs(Root / "Main.scene.json"));
	Session.Select(Session.GetScene().GetChildren(Lamp).front());
	const auto Brighten = [this](float Intensity)
	{
		Edit("Lamp.prefab.json",
			 [Intensity](FJson& Document)
			 { Document["Entities"][1]["Components"]["PointLight"]["Intensity"] = Intensity; });
	};
	Brighten(4.0f);
	Session.BeginEditGroup("Group");
	CHECK_FALSE(Session.RefreshPrefabs());
	Session.EndEditGroup();
	REQUIRE(Session.RefreshPrefabs());
	CHECK(GetBulbs() == std::vector<float>{4.0f, 4.0f});
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetScene().GetParent(Session.GetSelection()) == Session.GetScene().GetRoots()[1]);

	// Play begins with what is on disk, and nothing changes until it ends.
	Brighten(5.0f);
	REQUIRE(Session.BeginPlay());
	CHECK(GetBulbs() == std::vector<float>{5.0f, 5.0f});
	Brighten(6.0f);
	CHECK_FALSE(Session.RefreshPrefabs());
	CHECK_FALSE(Session.ApplyPrefab(Session.GetScene().GetRoots().front(), Error));
	CHECK(Error.find("Stop playing") != std::string::npos);
	REQUIRE(Session.EndPlay());
	CHECK(GetBulbs() == std::vector<float>{5.0f, 5.0f});
	REQUIRE(Session.RefreshPrefabs());
	CHECK(GetBulbs() == std::vector<float>{6.0f, 6.0f});

	// A part that is gone takes the selection with it.
	Edit("Lamp.prefab.json", [](FJson& Document) { Document["Entities"].erase(1); });
	REQUIRE(Session.RefreshPrefabs());
	CHECK(GetBulbs().empty());
	CHECK(Session.GetSelection().IsNull());

	// Applying begins with the file as it is, too.
	Edit("Lamp.prefab.json",
		 [](FJson& Document) { Document["Entities"].push_back(FJson{{"Id", 8}, {"Name", "Foot"}, {"Parent", 0}}); });
	const FEntity First = Session.GetScene().GetRoots().front();
	Session.GetScene().GetRegistry().AddComponent<FPointLightComponent>(First).Intensity = 2.0f;
	Session.MarkModified("Edit");
	REQUIRE(Session.ApplyPrefab(First, Error));
	CHECK(GetBulbs() == std::vector<float>{2.0f, 2.0f});
	CHECK_FALSE(Find("Foot").IsNull());
	CHECK(LoadJsonFile(GetFile("Lamp.prefab.json"))->at("Entities").size() == 2);
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "A prefab that is replaced keeps the changes of its instances by name")
{
	MakeLamp();
	const FEntity Changed = Instantiate("Lamp.prefab.json");
	SetBulb(Changed, 7.0f);
	REQUIRE(Session.BreakPrefabLink(Find("Lamp")));
	// A new lamp from the plain entities, with something before the bulb.
	const FEntity Lamp = Find("Lamp");
	FScene& Scene = Session.GetScene();
	const FEntity Foot = Session.CreateEntity("Foot", Lamp);
	REQUIRE(Session.SetParent(Scene.GetChildren(Lamp).front(), Foot));
	REQUIRE(Session.SetParent(Scene.GetChildren(Foot).front(), Lamp));
	REQUIRE_MESSAGE(Session.SavePrefab(Lamp, GetFile("Lamp.prefab.json"), Error), Error);
	CHECK(GetBulbs() == std::vector<float>{3.0f, 7.0f});
	CHECK(Session.GetScene().GetRegistry().Num() == 6);
	CHECK(Session.GetPrefab(Find("Lamp")) == "Prefabs/Lamp.prefab.json");
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "Prefabs cannot get into themselves")
{
	const FEntity Lamp = MakeLamp();
	const FEntity Room = Session.CreateEntity("Room");
	REQUIRE(Session.SetParent(Lamp, Room));
	REQUIRE_MESSAGE(Session.SavePrefab(Room, GetFile("Room.prefab.json"), Error), Error);
	CHECK(Session.GetPrefab(Lamp) == "Prefabs/Room.prefab.json");

	// The room with a lamp in it cannot be the lamp.
	CHECK_FALSE(Session.SavePrefab(Room, GetFile("Lamp.prefab.json"), Error));
	CHECK(Error.find("instance of itself") != std::string::npos);
	CHECK(GetBulbInFile("Lamp.prefab.json") == 3.0f);

	// Nor can a room be put into the lamp while that is open.
	REQUIRE(Session.OpenScene(GetFile("Lamp.prefab.json"), Error, Warnings));
	CHECK(Instantiate("Room.prefab.json").IsNull());
	CHECK(Error.find("the prefab that is open") != std::string::npos);
	CHECK(Instantiate("Lamp.prefab.json").IsNull());
	CHECK(Session.GetScene().GetRegistry().Num() == 2);

	// What is saved there is in the scenes that have it.
	SetBulb(Find("Lamp"), 11.0f);
	REQUIRE(Session.SaveScene());
	std::filesystem::last_write_time(GetFile("Lamp.prefab.json"),
									 std::filesystem::last_write_time(GetFile("Lamp.prefab.json")) +
										 std::chrono::seconds(2));
	Session.NewScene();
	Session.RefreshPrefabs();
	REQUIRE_FALSE(Instantiate("Room.prefab.json").IsNull());
	CHECK(GetBulbs() == std::vector<float>{11.0f});
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "Copies of instances are instances")
{
	MakeLamp();
	SetBulb(Find("Lamp"), 6.0f);
	const FEntity Copy = Session.DuplicateEntity(Find("Lamp"));
	CHECK(Session.GetPrefab(Copy) == "Prefabs/Lamp.prefab.json");
	const std::string Text = Session.CopyEntity(Copy);
	CHECK(Text.find("\"Prefab\"") != std::string::npos);
	const FEntity Pasted = Session.Paste(Text, NullEntity, Error, Warnings);
	REQUIRE_FALSE(Pasted.IsNull());
	CHECK(GetBulbs() == std::vector<float>{6.0f, 6.0f, 6.0f});
	// A part of one is an entity of its own.
	const FEntity Bulb = Session.DuplicateEntity(Session.GetScene().GetChildren(Pasted).front());
	CHECK(Session.GetPrefab(Bulb).empty());
	CHECK(Session.GetScene().GetParent(Bulb) == Pasted);
	REQUIRE(Session.SaveSceneAs(Root / "Main.scene.json"));
	REQUIRE(Session.OpenScene(Root / "Main.scene.json", Error, Warnings));
	CHECK(Warnings.empty());
	CHECK(GetBulbs() == std::vector<float>{6.0f, 6.0f, 6.0f, 6.0f});
}

namespace
{
/** Draws one panel, whose items are pressed by their ids. */
struct FPrefabPanelDriver
{
	FHeadlessImGui Ui;
	std::function<EPrefabRequest()> DrawPanel;
	/** What the last Press made the panel ask for. */
	EPrefabRequest Request = EPrefabRequest::None;

	void Frames(int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Ui.Frame(
				[this]
				{
					ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
					ImGui::SetNextWindowSize(ImVec2(400.0f, 700.0f));
					const EPrefabRequest Asked = DrawPanel();
					Request = Asked == EPrefabRequest::None ? Request : Asked;
				});
		}
	}

	void PressId(ImGuiID Id)
	{
		Request = EPrefabRequest::None;
		ImGui::ActivateItemByID(Id);
		Frames(3);
	}

	void Press(std::initializer_list<const char*> Names)
	{
		ImGuiID Id = ImGui::FindWindowByName(DetailsPanelName)->ID;
		for (const char* Name : Names)
		{
			Id = ImHashStr(Name, 0, Id);
		}
		PressId(Id);
	}

	/** An item of the popup that was opened last. */
	void PressInPopup(const char* Name)
	{
		const ImVector<ImGuiPopupData>& Popups = ImGui::GetCurrentContext()->OpenPopupStack;
		REQUIRE(Popups.Size > 0);
		PressId(ImHashStr(Name, 0, Popups.back().Window->ID));
	}
};
} // namespace

TEST_CASE_FIXTURE(FPrefabSessionFixture, "The Details panel takes an instance's changes back, and applies them")
{
	MakeLamp();
	const FEntity Lamp = Instantiate("Lamp.prefab.json");
	const FEntity Bulb = Session.GetScene().GetChildren(Lamp).front();
	FRegistry& Registry = Session.GetScene().GetRegistry();
	SetBulb(Lamp, 9.0f);
	Registry.GetComponent<FPointLightComponent>(Bulb).bCastShadows = false;
	Session.MarkModified("Edit PointLight");
	Session.Select(Bulb);
	FPrefabPanelDriver Panel;
	Panel.DrawPanel = [this] { return DrawDetailsPanel(Session, &Assets); };
	Panel.Frames(2);

	// Only what is changed has a button.
	const std::string Before = Session.GetUndoDescription();
	Panel.Press({"PointLight", "##Properties", "Color", "R"});
	CHECK(Session.GetUndoDescription() == Before);
	Panel.Press({"PointLight", "##Properties", "Intensity", "R"});
	CHECK(Session.GetUndoDescription() == "Revert Intensity");
	CHECK(Registry.GetComponent<FPointLightComponent>(Bulb).Intensity == 3.0f);
	CHECK_FALSE(Registry.GetComponent<FPointLightComponent>(Bulb).bCastShadows);

	// A component that was removed can be had again.
	Session.RemoveComponent(Bulb, *Types.FindComponentType("PointLight"));
	Panel.Press({"PointLight", "R"});
	CHECK(Registry.HasComponent<FPointLightComponent>(Bulb));

	// The prefab as a whole.
	Panel.Press({"Prefab", "Open"});
	CHECK(Panel.Request == EPrefabRequest::Open);
	SetBulb(Lamp, 12.0f);
	Panel.Press({"Prefab", "Revert"});
	CHECK(GetBulbs() == std::vector<float>{3.0f, 3.0f});
	CHECK(Session.GetPrefab(Session.GetSelection()) == "Prefabs/Lamp.prefab.json");
	SetBulb(Session.GetPrefabInstance(Session.GetSelection()), 12.0f);
	Panel.Press({"Prefab", "Apply"});
	CHECK(GetBulbs() == std::vector<float>{12.0f, 12.0f});

	// While a game plays nothing can be done about it.
	REQUIRE(Session.BeginPlay());
	Panel.Press({"Prefab", "Unlink"});
	CHECK_FALSE(Session.GetPrefabInstance(Session.GetSelection()).IsNull());
	REQUIRE(Session.EndPlay());

	// A prefab that is gone is said, and its instance can become plain entities.
	REQUIRE(Session.SaveSceneAs(Root / "Main.scene.json"));
	std::filesystem::remove(GetFile("Lamp.prefab.json"));
	FAssetManager Fresh(Root);
	FEditorSession Later(Types, &Fresh);
	REQUIRE(Later.OpenScene(Root / "Main.scene.json", Error, Warnings));
	const FEntity Missing = Later.GetScene().GetRoots().front();
	Later.Select(Missing);
	Panel.DrawPanel = [&] { return DrawDetailsPanel(Later, &Fresh); };
	Panel.Frames(2);
	Panel.Press({"Prefab", "Apply"});
	CHECK(Panel.Request == EPrefabRequest::None);
	CHECK_FALSE(std::filesystem::exists(GetFile("Lamp.prefab.json")));
	Panel.Press({"Prefab", "Unlink"});
	CHECK(Later.GetPrefabInstance(Missing).IsNull());
	Panel.Press({"Prefab", "Open"});
	CHECK(Panel.Request == EPrefabRequest::None);
}

TEST_CASE_FIXTURE(FPrefabSessionFixture, "The Outliner's menu of an instance has what can be done with its prefab")
{
	const FEntity Lamp = MakeLamp();
	const FEntity Plain = Session.CreateEntity("Plain");
	FPrefabPanelDriver Panel;
	Panel.DrawPanel = [this] { return DrawOutlinerPanel(Session, &Assets); };
	Panel.Frames(2);
	const auto OpenMenu = [&](FEntity Entity)
	{
		// Rows are found by where a click selects them, below the button that creates entities.
		ImGui::ClosePopupsOverWindow(nullptr, false);
		const ImGuiWindow* Window = ImGui::FindWindowByName(OutlinerPanelName);
		REQUIRE(Window != nullptr);
		ImVec2 Row(Window->WorkRect.Min.x + 60.0f, Window->WorkRect.Min.y + ImGui::GetFrameHeight());
		const auto Click = [&](ImGuiMouseButton Button)
		{
			ImGui::GetIO().AddMousePosEvent(Row.x, Row.y);
			Panel.Frames(1);
			ImGui::GetIO().AddMouseButtonEvent(Button, true);
			Panel.Frames(1);
			ImGui::GetIO().AddMouseButtonEvent(Button, false);
			Panel.Frames(2);
		};
		Session.Select(NullEntity);
		while (Session.GetSelection() != Entity && Row.y < Window->WorkRect.Max.y)
		{
			Row.y += 4.0f;
			Click(ImGuiMouseButton_Left);
		}
		REQUIRE(Session.GetSelection() == Entity);
		Click(ImGuiMouseButton_Right);
		REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	};

	OpenMenu(Plain);
	Panel.PressInPopup("Prefab");
	CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);

	OpenMenu(Lamp);
	Panel.PressInPopup("Prefab");
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 2);
	Panel.PressInPopup("Open Prefab");
	CHECK(Panel.Request == EPrefabRequest::Open);

	SetBulb(Lamp, 8.0f);
	OpenMenu(Lamp);
	Panel.PressInPopup("Prefab");
	Panel.PressInPopup("Apply to Prefab");
	CHECK(Session.GetUndoDescription() == "Apply to Prefab");
	CHECK(GetBulbInFile("Lamp.prefab.json") == 8.0f);

	SetBulb(Find("Lamp"), 9.0f);
	OpenMenu(Find("Lamp"));
	Panel.PressInPopup("Prefab");
	Panel.PressInPopup("Revert to Prefab");
	CHECK(GetBulbs() == std::vector<float>{8.0f});

	OpenMenu(Find("Lamp"));
	Panel.PressInPopup("Prefab");
	Panel.PressInPopup("Break Prefab Link");
	CHECK(Session.GetPrefab(Find("Lamp")).empty());
}
