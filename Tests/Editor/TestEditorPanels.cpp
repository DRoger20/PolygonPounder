#include "../AnimatedFbx.h"
#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Editor/ContentBrowser.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Gameplay/GameTypes.h"

#include "FakeEditorScripting.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <functional>

namespace
{
FTypeRegistry MakeTypes()
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	return Types;
}

/** Draws a panel headless and clicks in it, and in the lists behind the arrows of the Details panel's properties. */
struct FPanelDriver
{
	FHeadlessImGui Ui;
	std::function<void()> DrawPanel;

	void Frame()
	{
		Ui.Frame(
			[this]
			{
				ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
				ImGui::SetNextWindowSize(ImVec2(400.0f, 700.0f));
				DrawPanel();
			});
	}

	void Click(const ImVec2& Position, ImGuiMouseButton Button = ImGuiMouseButton_Left)
	{
		ImGui::GetIO().AddMousePosEvent(Position.x, Position.y);
		Frame();
		ImGui::GetIO().AddMouseButtonEvent(Button, true);
		Frame();
		ImGui::GetIO().AddMouseButtonEvent(Button, false);
		Frame();
	}

	/** Opens the list of a property. Its arrow is found by moving down the panel's right side; false without one. */
	bool OpenList(const char* Component, const char* Property)
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(DetailsPanelName);
		ImGuiID Arrow = Window->ID;
		for (const char* Name : {Component, "##Properties", Property, "##Choose"})
		{
			Arrow = ImHashStr(Name, 0, Arrow);
		}
		const float X = Window->WorkRect.Max.x - 6.0f;
		for (float Y = Window->WorkRect.Min.y; Y < Window->WorkRect.Max.y; Y += 4.0f)
		{
			ImGui::GetIO().AddMousePosEvent(X, Y);
			Frame();
			if (ImGui::GetCurrentContext()->HoveredId == Arrow)
			{
				Click(ImVec2(X, Y));
				Frame();
				return ImGui::GetCurrentContext()->OpenPopupStack.Size == 1;
			}
		}
		return false;
	}

	void ClickRow(int32 Row)
	{
		const ImVec2 Start = ImGui::GetCurrentContext()->OpenPopupStack[0].Window->DC.CursorStartPos;
		Click(
			ImVec2(Start.x + 5.0f, Start.y + (static_cast<float>(Row) + 0.5f) * ImGui::GetTextLineHeightWithSpacing()));
		Frame();
	}
};
} // namespace

TEST_CASE("The Outliner draws nested entities and deletes the selection with the Delete key")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Parent = Session.CreateEntity("Parent");
	const FEntity Child = Session.CreateEntity("Child", Parent);
	Session.CreateEntity("Grandchild", Child);
	const FEntity Other = Session.CreateEntity("Other");
	Session.Select(Child);

	FHeadlessImGui Ui;
	Ui.Frame(
		[&Session]
		{
			ImGui::SetNextWindowFocus();
			DrawOutlinerPanel(Session, nullptr);
		});
	CHECK(Session.GetScene().GetRegistry().IsValid(Child));

	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
	Ui.Frame([&Session] { DrawOutlinerPanel(Session, nullptr); });
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
	Ui.Frame([&Session] { DrawOutlinerPanel(Session, nullptr); });

	CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Child));
	CHECK(Session.GetScene().GetRegistry().IsValid(Parent));
	CHECK(Session.GetScene().GetRegistry().IsValid(Other));
	CHECK(Session.GetSelection().IsNull());
}

TEST_CASE("An entity's menu in the Outliner asks to save it as a prefab, but not while playing")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Fire = Session.CreateEntity("Fire");
	Session.CreateEntity("Other");
	int32 NumAsked = 0;
	FPanelDriver Panel;
	Panel.DrawPanel = [&] { NumAsked += DrawOutlinerPanel(Session, nullptr) == EPrefabRequest::SaveAs ? 1 : 0; };
	Panel.Frame();

	// Its row is where a click selects it, somewhere below the button that creates entities.
	const ImGuiWindow* Window = ImGui::FindWindowByName(OutlinerPanelName);
	REQUIRE(Window != nullptr);
	ImVec2 Row(Window->WorkRect.Min.x + 40.0f, Window->WorkRect.Min.y + ImGui::GetFrameHeight());
	while (Session.GetSelection() != Fire && Row.y < Window->WorkRect.Max.y)
	{
		Row.y += 4.0f;
		Panel.Click(Row);
	}
	REQUIRE(Session.GetSelection() == Fire);
	Session.Select(NullEntity);

	constexpr int32 SaveAsPrefabRow = 2;
	Panel.Click(Row, ImGuiMouseButton_Right);
	Panel.Frame();
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	CHECK(NumAsked == 0);
	Panel.ClickRow(SaveAsPrefabRow);
	CHECK(NumAsked == 1);
	CHECK(Session.GetSelection() == Fire);
	// None was made or deleted, as the menu's other items do.
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0);

	REQUIRE(Session.BeginPlay());
	Panel.Click(Row, ImGuiMouseButton_Right);
	Panel.Frame();
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	Panel.ClickRow(SaveAsPrefabRow);
	CHECK(NumAsked == 1);
}

namespace
{
/** An Outliner with a few entities, whose rows can be clicked and dragged. */
struct FOutlinerDriver : FPanelDriver
{
	FTypeRegistry Types = MakeTypes();
	FEditorSession Session{Types};

	FOutlinerDriver()
	{
		// As the editor has it.
		ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
		DrawPanel = [this] { DrawOutlinerPanel(Session, nullptr); };
	}

	/** The id of an entity's row, which is within those of the entities above it. */
	ImGuiID GetRowId(FEntity Entity) const
	{
		if (Entity.IsNull())
		{
			return ImHashStr("Entities", 0, ImGui::FindWindowByName(OutlinerPanelName)->ID);
		}
		const int32 Index = static_cast<int32>(Entity.Index);
		const int32 Generation = static_cast<int32>(Entity.Generation);
		const ImGuiID Above = GetRowId(Session.GetScene().GetParent(Entity));
		return ImHashStr(
			"##Entity", 0, ImHashData(&Generation, sizeof(int32), ImHashData(&Index, sizeof(int32), Above)));
	}

	/** Where an entity's row is, found by moving the mouse down the panel, or nothing if it shows none. */
	std::optional<ImVec2> FindRow(FEntity Entity)
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(OutlinerPanelName);
		const ImGuiID Id = GetRowId(Entity);
		for (float Y = Window->WorkRect.Min.y; Y < Window->InnerRect.Max.y; Y += 4.0f)
		{
			ImGui::GetIO().AddMousePosEvent(120.0f, Y);
			Frame();
			if (ImGui::GetCurrentContext()->HoveredId == Id)
			{
				return ImVec2(120.0f, Y);
			}
		}
		return std::nullopt;
	}

	void ClickEntity(FEntity Entity, ImGuiKey Modifier = ImGuiKey_None, ImGuiMouseButton Button = ImGuiMouseButton_Left)
	{
		const std::optional<ImVec2> Row = FindRow(Entity);
		REQUIRE(Row.has_value());
		if (Modifier != ImGuiKey_None)
		{
			ImGui::GetIO().AddKeyEvent(Modifier, true);
		}
		Click(*Row, Button);
		if (Modifier != ImGuiKey_None)
		{
			ImGui::GetIO().AddKeyEvent(Modifier, false);
		}
		Frame();
	}
};

/** What ImGui takes for Ctrl, which is Cmd on macOS. */
ImGuiKey GetCtrl()
{
	return ImGui::GetIO().ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
}
} // namespace

TEST_CASE("Ctrl and Shift select several entities in the Outliner, and its menu is about all of them")
{
	FOutlinerDriver Panel;
	FEditorSession& Session = Panel.Session;
	const FEntity A = Session.CreateEntity("A");
	const FEntity B = Session.CreateEntity("B");
	const FEntity Child = Session.CreateEntity("Child", B);
	const FEntity C = Session.CreateEntity("C");
	Session.Select(NullEntity);
	Panel.Frame();
	Panel.Frame();
	using FEntities = std::vector<FEntity>;

	// A child's row shows once those above it are opened, which selecting it elsewhere does.
	CHECK_FALSE(Panel.FindRow(Child).has_value());
	Session.Select(Child);
	Panel.Frame();
	Panel.Frame();
	CHECK(Panel.FindRow(Child).has_value());

	Panel.ClickEntity(A);
	CHECK(Session.GetSelectedEntities() == FEntities{A});
	Panel.ClickEntity(C, GetCtrl());
	CHECK(Session.GetSelectedEntities() == FEntities{A, C});
	Panel.ClickEntity(A, GetCtrl());
	CHECK(Session.GetSelectedEntities() == FEntities{C});
	// From the last one that was clicked to this one, which is the active one then.
	Panel.ClickEntity(C);
	Panel.ClickEntity(B, ImGuiMod_Shift);
	CHECK(Session.GetSelectedEntities().size() == 3);
	CHECK(Session.GetSelection() == B);
	CHECK_FALSE(Session.IsSelected(A));
	Panel.ClickEntity(A);
	Panel.ClickEntity(Child, ImGuiMod_Shift);
	CHECK(Session.GetSelectedEntities() == FEntities{A, B, Child});

	// The menu of one that is selected keeps the others, and what it does is done to all.
	constexpr int32 DuplicateRow = 1;
	constexpr int32 SaveAsPrefabRow = 2;
	Panel.ClickEntity(A, ImGuiKey_None, ImGuiMouseButton_Right);
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	CHECK(Session.GetSelectedEntities().size() == 3);
	// Only one entity makes a prefab.
	Panel.ClickRow(SaveAsPrefabRow);
	CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	Panel.ClickRow(DuplicateRow);
	CHECK(Session.GetScene().GetRegistry().Num() == 7);
	CHECK(Session.GetUndoDescription() == "Duplicate");
	CHECK(Session.GetSelectedEntities().size() == 2);

	const auto PressEscape = [&Panel]
	{
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
		Panel.Frame();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
		Panel.Frame();
		Panel.Frame();
	};

	// The menu of one that is not selected is about that one. Closing a menu leaves the selection as it is.
	Panel.ClickEntity(C, ImGuiKey_None, ImGuiMouseButton_Right);
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	PressEscape();
	CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0);
	CHECK(Session.GetSelectedEntities() == FEntities{C});
	Panel.ClickEntity(A, GetCtrl());
	Panel.ClickEntity(A, ImGuiKey_None, ImGuiMouseButton_Right);
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	PressEscape();
	CHECK(Session.GetSelectedEntities() == FEntities{C, A});
	// Escape in the panel clears it.
	PressEscape();
	CHECK(Session.GetSelectedEntities().empty());

	// Delete is for all of them too.
	Session.SetSelection(FEntities{A, B});
	Panel.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
	Panel.Frame();
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
	Panel.Frame();
	CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(A));
	CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Child));
	CHECK(Session.GetScene().GetRegistry().IsValid(C));
}

TEST_CASE("Entities that are selected together are dragged together in the Outliner")
{
	FOutlinerDriver Panel;
	FEditorSession& Session = Panel.Session;
	const FEntity Folder = Session.CreateEntity("Folder");
	const FEntity A = Session.CreateEntity("A");
	const FEntity B = Session.CreateEntity("B");
	const FEntity C = Session.CreateEntity("C");
	Session.SetSelection(std::vector<FEntity>{A, C});
	Panel.Frame();
	Panel.Frame();
	const auto Drag = [&](FEntity From, FEntity To)
	{
		const std::optional<ImVec2> End = Panel.FindRow(To);
		const std::optional<ImVec2> Start = Panel.FindRow(From);
		REQUIRE(Start.has_value());
		REQUIRE(End.has_value());
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Panel.Frame();
		ImGui::GetIO().AddMousePosEvent(Start->x + 30.0f, Start->y);
		Panel.Frame();
		ImGui::GetIO().AddMousePosEvent(End->x, End->y);
		Panel.Frame();
		Panel.Frame();
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Panel.Frame();
		Panel.Frame();
	};

	Drag(C, Folder);
	const FScene& Scene = Session.GetScene();
	CHECK(Scene.GetParent(A) == Folder);
	CHECK(Scene.GetParent(C) == Folder);
	CHECK(Scene.GetParent(B).IsNull());
	CHECK(Session.GetUndoDescription() == "Reparent");
	CHECK(Session.GetSelectedEntities().size() == 2);

	// One that is not selected goes alone, and the selection stays for the Details panel.
	Drag(B, Folder);
	CHECK(Scene.GetParent(B) == Folder);
	CHECK(Session.GetSelectedEntities().size() == 2);
}

TEST_CASE("What is changed in the Details panel is changed in all selected entities that have it")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	std::vector<FEntity> Lamps;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FEntity Lamp = Session.CreateEntity("Lamp");
		Registry.GetComponent<FTransformComponent>(Lamp).Position = glm::vec3(static_cast<float>(Index), 2.0f, 0.0f);
		Registry.AddComponent<FPointLightComponent>(Lamp).bCastShadows = Index != 1;
		Lamps.push_back(Lamp);
	}
	Registry.AddComponent<FAudioSourceComponent>(Lamps[0]);
	Session.SetSelection(Lamps);
	FPanelDriver Panel;
	Panel.DrawPanel = [&] { DrawDetailsPanel(Session, nullptr); };
	Panel.Frame();
	Panel.Frame();

	const ImGuiWindow* Window = ImGui::FindWindowByName(DetailsPanelName);
	REQUIRE(Window != nullptr);
	const auto GetId = [Window](std::initializer_list<const char*> Names)
	{
		ImGuiID Id = Window->ID;
		for (const char* Name : Names)
		{
			Id = ImHashStr(Name, 0, Id);
		}
		return Id;
	};
	const auto Press = [&](ImGuiID Id)
	{
		ImGui::ActivateItemByID(Id);
		Panel.Frame();
		Panel.Frame();
	};

	// The last one's value turns, and the others get what it has then.
	Press(GetId({"PointLight", "##Properties", "CastShadows", "##Value"}));
	for (FEntity Lamp : Lamps)
	{
		CHECK_FALSE(Registry.GetComponent<FPointLightComponent>(Lamp).bCastShadows);
	}
	CHECK(Session.GetUndoDescription() == "Edit PointLight");
	Session.Commit();

	// Components that only some have are not shown, but offered, and are added to those without them.
	Press(GetId({"AudioSource"}));
	Press(GetId({"Add Component"}));
	REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
	Registry.GetComponent<FAudioSourceComponent>(Lamps[0]).Volume = 0.25f;
	const ImGuiWindow* Popup = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
	Press(ImHashStr("AudioSource", 0, Popup->ID));
	for (FEntity Lamp : Lamps)
	{
		CHECK(Registry.HasComponent<FAudioSourceComponent>(Lamp));
	}
	CHECK(Registry.GetComponent<FAudioSourceComponent>(Lamps[0]).Volume == 0.25f);
	CHECK(Session.GetUndoDescription() == "Add AudioSource");
}

TEST_CASE("The Details panel draws every engine component and every kind of script field")
{
	const FTypeRegistry Types = MakeTypes();
	const std::filesystem::path Root = std::filesystem::temp_directory_path();
	FAssetManager Assets(Root);
	FEditorSession Session(Types, &Assets);
	const FEntity Target = Session.CreateEntity("Target");
	const FEntity Entity = Session.CreateEntity("Everything");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
	{
		Session.AddComponent(Entity, *Type);
	}
	FScriptEntry Entry;
	Entry.ClassName = "Game.Everything";
	Entry.Fields = {
		{"Bool", FDynamicValue(true)},
		{"Int", FDynamicValue(int32(-3))},
		{"UInt", FDynamicValue(uint32(3))},
		{"Float", FDynamicValue(1.5f)},
		{"Vec2", FDynamicValue(glm::vec2(1.0f))},
		{"Vec3", FDynamicValue(glm::vec3(1.0f))},
		{"Vec4", FDynamicValue(glm::vec4(1.0f))},
		{"Quat", FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f))},
		{"String", FDynamicValue(std::string("Text"))},
		{"Entity", FDynamicValue(Target)},
		{"MissingEntity", FDynamicValue(FEntity{4000, 1})},
		{"Asset", FDynamicValue(FAssetRef{EAssetType::Sound, InvalidAssetId})},
	};
	Registry.GetComponent<FScriptComponent>(Entity).Scripts.push_back(Entry);
	Registry.GetComponent<FScriptComponent>(Entity).Scripts.emplace_back();

	FHeadlessImGui Ui;
	Session.Select(Entity);
	const FEditorSession& ConstSession = Session;
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Ui.Frame([&Session, &Assets] { DrawDetailsPanel(Session, &Assets); });
		Ui.Frame([&Session] { DrawDetailsPanel(Session, nullptr); });
	}
	// Drawing alone changes nothing.
	CHECK(Registry.GetComponent<FScriptComponent>(Entity).Scripts.size() == 2);
	CHECK(Registry.GetComponent<FScriptComponent>(Entity).Scripts[0] == Entry);
	CHECK(ConstSession.GetScene().GetRegistry().IsValid(Entity));

	Session.Select(NullEntity);
	Ui.Frame([&Session, &Assets] { DrawDetailsPanel(Session, &Assets); });
}

TEST_CASE("The Details panel offers the animations of a model's file, and the bones of the model above an entity")
{
	const std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_details_model";
	std::filesystem::remove_all(Root);
	std::filesystem::create_directories(Root);
	std::ofstream(Root / "Pole.fbx", std::ios::binary) << MakePoleFbx();

	const FTypeRegistry Types = MakeTypes();
	FAssetManager Assets(Root);
	FAnimationLibrary Library;
	RegisterAnimationAssets(Assets, Library);
	FEditorSession Session(Types, &Assets);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	const FEntity Model = Session.CreateEntity("Model");
	const FEntity Hat = Session.CreateEntity("Hat", Model);
	REQUIRE(Session.AddComponent(Model, *Types.FindComponentType("AnimationPlayer")));
	REQUIRE(Session.AddComponent(Hat, *Types.FindComponentType("BoneAttachment")));
	FAnimationPlayerComponent& Player = Registry.GetComponent<FAnimationPlayerComponent>(Model);
	Player.AnimationId = Assets.Load(EAssetType::Animation, "Pole.fbx#Bend");
	Session.Commit();

	FPanelDriver Details;
	Details.DrawPanel = [&] { DrawDetailsPanel(Session, &Assets); };

	Session.Select(Model);
	Details.Frame();
	Details.Frame();
	// There is no list for what is not set, as its file is not known.
	CHECK_FALSE(Details.OpenList("AnimationPlayer", "Skeleton"));
	REQUIRE(Details.OpenList("AnimationPlayer", "Animation"));
	Details.ClickRow(1);
	CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0);
	CHECK(Assets.GetAssetPath(EAssetType::Animation, Player.AnimationId) == "Pole.fbx#Slide");
	Session.Commit();
	CHECK(Session.GetUndoDescription() == "Edit AnimationPlayer");

	// The bones are the ones of the skeleton that the model has now.
	std::string& Bone = Registry.GetComponent<FBoneAttachmentComponent>(Hat).Bone;
	Session.Select(Hat);
	Details.Frame();
	Details.Frame();
	REQUIRE(Details.OpenList("BoneAttachment", "Bone"));
	Details.ClickRow(0);
	CHECK(Bone.empty());
	ImGui::ClosePopupsOverWindow(nullptr, false);
	Player.SkeletonId = Assets.Load(EAssetType::Skeleton, "Pole.fbx");
	Library.UpdatePoses(Session.GetScene());
	const std::vector<FSkeletonBone>& Bones = Library.FindSkeleton(Player.SkeletonId)->GetBones();
	REQUIRE(Bones.size() > 2);
	REQUIRE(Details.OpenList("BoneAttachment", "Bone"));
	Details.ClickRow(2);
	CHECK(Bone == Bones[2].Name);

	std::error_code Error;
	std::filesystem::remove_all(Root, Error);
}

TEST_CASE("The Details panel offers the game's modes for a scene's World Settings, and none")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Settings = Session.CreateEntity("World Settings");
	REQUIRE(Session.AddComponent(Settings, *Types.FindComponentType("WorldSettings")));
	std::string& GameMode = Session.GetScene().GetRegistry().GetComponent<FWorldSettingsComponent>(Settings).GameMode;
	Session.Commit();
	Session.Select(Settings);

	FFakeEditorScripting Gameplay;
	Gameplay.GameModes = {"GameModeBase", "ShooterGameMode"};
	FPanelDriver Details;
	Details.DrawPanel = [&] { DrawDetailsPanel(Session, nullptr, nullptr, &Gameplay); };
	Details.Frame();
	Details.Frame();
	REQUIRE(Details.OpenList("WorldSettings", "GameMode"));
	Details.ClickRow(2);
	CHECK(GameMode == "ShooterGameMode");
	REQUIRE(Details.OpenList("WorldSettings", "GameMode"));
	Details.ClickRow(0);
	CHECK(GameMode == "None");
	Session.Commit();
	CHECK(Session.GetUndoDescription() == "Edit WorldSettings");

	// Without C++ code there is still None.
	GameMode.clear();
	Details.DrawPanel = [&] { DrawDetailsPanel(Session, nullptr); };
	REQUIRE(Details.OpenList("WorldSettings", "GameMode"));
	Details.ClickRow(0);
	CHECK(GameMode == "None");
}

TEST_CASE("A scene file is dropped from the Content Browser on the property that names one")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Town = Session.CreateEntity("Town");
	REQUIRE(Session.AddComponent(Town, *Types.FindComponentType("LevelStreaming")));
	const std::string& Scene = Session.GetScene().GetRegistry().GetComponent<FLevelStreamingComponent>(Town).Scene;
	Session.Commit();
	Session.Select(Town);

	FPanelDriver Details;
	bool bDragging = false;
	Details.DrawPanel = [&]
	{
		DrawDetailsPanel(Session, nullptr);
		if (bDragging && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern))
		{
			const std::string Path = "Scenes/Town.scene.json";
			ImGui::SetDragDropPayload(EditorDragAsset, Path.data(), Path.size());
			ImGui::EndDragDropSource();
		}
	};
	Details.Frame();
	Details.Frame();
	ImGuiID Field = ImGui::FindWindowByName(DetailsPanelName)->ID;
	for (const char* Name : {"LevelStreaming", "##Properties", "Scene", "##Value"})
	{
		Field = ImHashStr(Name, 0, Field);
	}
	const ImRect Panel = ImGui::FindWindowByName(DetailsPanelName)->WorkRect;
	ImVec2 Place(glm::mix(Panel.Min.x, Panel.Max.x, 0.7f), Panel.Min.y);
	while (Place.y < Panel.Max.y && ImGui::GetCurrentContext()->HoveredId != Field)
	{
		Place.y += 4.0f;
		ImGui::GetIO().AddMousePosEvent(Place.x, Place.y);
		Details.Frame();
	}
	REQUIRE(ImGui::GetCurrentContext()->HoveredId == Field);

	// The button went down elsewhere.
	ImGui::GetIO().AddMousePosEvent(390.0f, 695.0f);
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
	Details.Frame();
	Details.Frame();
	bDragging = true;
	ImGui::GetIO().AddMousePosEvent(Place.x, Place.y);
	Details.Frame();
	Details.Frame();
	CHECK(Scene.empty());
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
	Details.Frame();
	Details.Frame();
	CHECK(Scene == "Scenes/Town.scene.json");
	bDragging = false;
	Details.Frame();
	Session.Commit();
	CHECK(Session.GetUndoDescription() == "Edit LevelStreaming");
}

TEST_CASE("The log and content panels draw without input changing anything")
{
	FEditorLog Log;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Log.Add(Index % 2 == 0 ? ELogVerbosity::Error : ELogVerbosity::Log, "Test", "Line " + std::to_string(Index));
	}
	FContentBrowser Browser(std::filesystem::path(PP_TEST_DATA_DIR));
	REQUIRE_FALSE(Browser.GetEntries().empty());

	FHeadlessImGui Ui;
	std::optional<std::filesystem::path> SceneToOpen;
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Ui.Frame(
			[&]
			{
				DrawOutputLogPanel(Log);
				SceneToOpen = Browser.Draw();
			});
	}
	CHECK(Log.GetNumLines() == 200);
	CHECK_FALSE(SceneToOpen.has_value());
	CHECK(Browser.GetFolder().empty());
}

TEST_CASE("EditorInputText edits a std::string of any length")
{
	FHeadlessImGui Ui;
	std::string Text = "Hello";
	bool bChanged = false;
	const auto Draw = [&](bool bFocus)
	{
		ImGui::Begin("Text");
		if (bFocus)
		{
			ImGui::SetKeyboardFocusHere();
		}
		bChanged |= EditorInputText("##Text", Text);
		ImGui::End();
	};
	// Focus is requested in one frame and the field becomes active in the next.
	Ui.Frame([&] { Draw(true); });
	Ui.Frame([&] { Draw(false); });
	CHECK_FALSE(bChanged);

	const std::string Long(300, 'x');
	ImGui::GetIO().AddInputCharactersUTF8(Long.c_str());
	Ui.Frame([&] { Draw(false); });
	Ui.Frame([&] { Draw(false); });
	CHECK(bChanged);
	// Focusing from code may select the old text, so typing replaces it or appends to it.
	CHECK(Text.size() >= Long.size());
	CHECK(Text.find(Long) != std::string::npos);
}

TEST_CASE("EditorInputMultiLineText grows with its lines, which Enter starts")
{
	FHeadlessImGui Ui;
	std::string Text;
	bool bFocus = true;
	float Height = 0.0f;
	const auto Frame = [&]
	{
		Ui.Frame(
			[&]
			{
				ImGui::Begin("Text");
				if (std::exchange(bFocus, false))
				{
					ImGui::SetKeyboardFocusHere();
				}
				EditorInputMultiLineText("##Text", Text);
				Height = ImGui::GetItemRectSize().y;
				ImGui::End();
			});
	};
	// Focus is requested in one frame and the field becomes active in the next.
	Frame();
	Frame();
	const float EmptyHeight = Height;
	for (const char* Line : {"one", "two", "three", "four"})
	{
		ImGui::GetIO().AddInputCharactersUTF8(Line);
		Frame();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
		Frame();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
		Frame();
	}
	CHECK(Text == "one\ntwo\nthree\nfour\n");
	const float LineHeight = ImGui::GetTextLineHeight();
	CHECK(Height == doctest::Approx(EmptyHeight + 3.0f * LineHeight));

	// Beyond a few lines it scrolls.
	Text = std::string(50, '\n');
	Frame();
	CHECK(Height == doctest::Approx(EmptyHeight + 4.0f * LineHeight));
}

TEST_CASE("EditorInputRotation edits pitch, yaw and roll, and keeps its angles while dragging past 90 degrees")
{
	FHeadlessImGui Ui;
	glm::quat Rotation = FRotator(80.0f, 30.0f, 0.0f).Quaternion();
	int32 NumChanges = 0;
	const auto Draw = [&]
	{
		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(400.0f, 100.0f));
		ImGui::Begin("Host");
		ImGui::SetNextItemWidth(300.0f);
		NumChanges += EditorInputRotation("##Rotation", Rotation) ? 1 : 0;
		ImGui::End();
	};
	const auto Move = [&](const ImVec2& Position)
	{
		ImGui::GetIO().AddMousePosEvent(Position.x, Position.y);
		Ui.Frame(Draw);
	};
	const auto SetButton = [&](bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, bDown);
		Ui.Frame(Draw);
	};
	// A drag of Steps times 4 pixels to the right, at half a degree a pixel.
	const auto DragField = [&](const ImVec2& From, int32 Steps)
	{
		Move(From);
		SetButton(true);
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			Move(ImVec2(From.x + 4.0f * static_cast<float>(Step), From.y));
		}
		SetButton(false);
	};
	// The same rotation, either way round.
	const auto Same = [](const glm::quat& A, const glm::quat& B) { return std::abs(glm::dot(A, B)) > 0.99999f; };
	Ui.Frame(Draw);
	Ui.Frame(Draw);

	// Pitch, yaw and roll side by side, as the X, Y and Z of a vector.
	const ImGuiWindow* Host = ImGui::FindWindowByName("Host");
	REQUIRE(Host != nullptr);
	const ImVec2 Start = Host->DC.CursorStartPos;
	const float Spacing = ImGui::GetStyle().ItemInnerSpacing.x;
	const float FieldWidth = (300.0f - Spacing * 2.0f) / 3.0f;
	const auto Field = [&](int32 Index)
	{
		return ImVec2(Start.x + (FieldWidth + Spacing) * static_cast<float>(Index) + FieldWidth * 0.5f,
					  Start.y + ImGui::GetFrameHeight() * 0.5f);
	};
	const ImGuiID Widget = ImHashStr("##Rotation", 0, Host->ID);
	Move(Field(0));
	CHECK(ImGui::GetCurrentContext()->HoveredId == ImHashStr("##Pitch", 0, Widget));
	Move(Field(2));
	CHECK(ImGui::GetCurrentContext()->HoveredId == ImHashStr("##Roll", 0, Widget));
	CHECK(NumChanges == 0);

	// 20 degrees more pitch, through looking straight up, which other angles would describe with yaw and roll.
	DragField(Field(0), 10);
	CHECK(NumChanges > 0);
	CHECK(Same(Rotation, FRotator(100.0f, 30.0f, 0.0f).Quaternion()));

	// Changed from elsewhere, the rotation shows its own angles again.
	Rotation = FRotator(0.0f, 45.0f, 0.0f).Quaternion();
	Ui.Frame(Draw);
	DragField(Field(2), 5);
	CHECK(Same(Rotation, FRotator(0.0f, 45.0f, 10.0f).Quaternion()));
	DragField(Field(1), 5);
	CHECK(Same(Rotation, FRotator(0.0f, 55.0f, 10.0f).Quaternion()));
}

TEST_CASE("EditorInputBits shows the bits that are set and changes them by ticking")
{
	FHeadlessImGui Ui;
	uint32 Bits = 0b101u;
	int32 NumChanges = 0;
	const auto Draw = [&]
	{
		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(300.0f, 100.0f));
		ImGui::Begin("Host");
		NumChanges += EditorInputBits("##Bits", Bits) ? 1 : 0;
		ImGui::End();
	};
	const auto Click = [&](const ImVec2& Position)
	{
		ImGui::GetIO().AddMousePosEvent(Position.x, Position.y);
		Ui.Frame(Draw);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Ui.Frame(Draw);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Ui.Frame(Draw);
	};
	Ui.Frame(Draw);
	const ImVec2 Closed = ImGui::FindWindowByName("Host")->DC.CursorStartPos;
	Click(ImVec2(Closed.x + 10.0f, Closed.y + ImGui::GetFrameHeight() * 0.5f));
	Ui.Frame(Draw);
	ImGuiContext& Context = *ImGui::GetCurrentContext();
	REQUIRE(Context.OpenPopupStack.Size == 1);
	CHECK(NumChanges == 0);

	// Two buttons, then the bits in rows of four.
	const ImGuiWindow* Popup = Context.OpenPopupStack[0].Window;
	REQUIRE(Popup != nullptr);
	const ImGuiStyle& Style = ImGui::GetStyle();
	const float Height = ImGui::GetFrameHeight();
	const ImVec2 Start = Popup->DC.CursorStartPos;
	const float FirstRow = Start.y + Height + Style.ItemSpacing.y + Style.CellPadding.y + Height * 0.5f;
	const ImVec2 Bit0(Start.x + Style.CellPadding.x + Height * 0.5f, FirstRow);
	const ImVec2 Bit4(Bit0.x, FirstRow + Height + Style.CellPadding.y * 2.0f);
	Click(Bit4);
	CHECK(Bits == 0b10101u);
	CHECK(NumChanges == 1);
	Click(Bit0);
	CHECK(Bits == 0b10100u);
	CHECK(NumChanges == 2);

	const ImVec2 All(Start.x + 5.0f, Start.y + Height * 0.5f);
	const float AllWidth = ImGui::CalcTextSize("All").x + Style.FramePadding.x * 2.0f;
	const ImVec2 None(Start.x + AllWidth + Style.ItemSpacing.x + 5.0f, All.y);
	Click(All);
	CHECK(Bits == 0xFFFFFFFFu);
	Click(None);
	CHECK(Bits == 0);
	CHECK(NumChanges == 4);
	// A click that changes nothing is no edit.
	Click(None);
	CHECK(NumChanges == 4);
}

TEST_CASE("Script field rows show the class's fields with saved values, defaults and stale values")
{
	const std::vector<FScriptField> Described = {
		{"Speed", FDynamicValue(2.0f)},
		{"Title", FDynamicValue(std::string("Hero"))},
		{"Lives", FDynamicValue(int32(3))},
	};
	FScriptEntry Entry;
	Entry.ClassName = "Game.Player";
	Entry.Fields = {
		{"Title", FDynamicValue(std::string("Villain"))},
		{"Lives", FDynamicValue(5.0f)}, // saved as a float, but the field is an int
		{"Removed", FDynamicValue(true)},
	};

	const std::vector<FScriptFieldRow> Rows = GetScriptFieldRows(Entry, &Described);
	REQUIRE(Rows.size() == 5);
	CHECK(Rows[0].Name == "Speed");
	CHECK(Rows[0].State == FScriptFieldRow::EState::Default);
	CHECK(std::get<float>(Rows[0].Value) == 2.0f);
	CHECK(Rows[1].Name == "Title");
	CHECK(Rows[1].State == FScriptFieldRow::EState::Saved);
	CHECK(std::get<std::string>(Rows[1].Value) == "Villain");
	CHECK(Rows[2].Name == "Lives");
	CHECK(Rows[2].State == FScriptFieldRow::EState::Default);
	CHECK(std::get<int32>(Rows[2].Value) == 3);
	// Saved values that match no field come last.
	CHECK(Rows[3].Name == "Lives");
	CHECK(Rows[3].State == FScriptFieldRow::EState::Stale);
	CHECK(Rows[4].Name == "Removed");
	CHECK(Rows[4].State == FScriptFieldRow::EState::Stale);

	// Without a description only the saved values show, all as saved.
	const std::vector<FScriptFieldRow> Saved = GetScriptFieldRows(Entry, nullptr);
	REQUIRE(Saved.size() == 3);
	CHECK(Saved[2].State == FScriptFieldRow::EState::Saved);
	CHECK(GetScriptFieldRows(FScriptEntry{}, &Described).size() == 3);
}

TEST_CASE("Editing a script field saves a value for it, and resetting removes it")
{
	FScriptEntry Entry;
	SetScriptFieldValue(Entry, "Speed", FDynamicValue(4.0f));
	REQUIRE(Entry.Fields.size() == 1);
	SetScriptFieldValue(Entry, "Speed", FDynamicValue(5.0f));
	REQUIRE(Entry.Fields.size() == 1);
	CHECK(std::get<float>(Entry.Fields[0].Value) == 5.0f);
	SetScriptFieldValue(Entry, "Title", FDynamicValue(std::string("A")));
	CHECK(Entry.Fields.size() == 2);

	CHECK(ResetScriptField(Entry, "Speed"));
	CHECK_FALSE(ResetScriptField(Entry, "Speed"));
	REQUIRE(Entry.Fields.size() == 1);
	CHECK(Entry.Fields[0].Name == "Title");
}

TEST_CASE("The Details panel asks scripting for a script's fields, but not while its class name is typed")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity("Scripted");
	FScriptComponent& Scripts = Session.GetScene().GetRegistry().AddComponent<FScriptComponent>(Entity);
	Scripts.Scripts.push_back(FScriptEntry{"Game.Player", {{"Speed", FDynamicValue(9.0f)}}});
	Scripts.Scripts.push_back(FScriptEntry{"Game.Unknown", {}});
	Scripts.Scripts.push_back(FScriptEntry{});
	const FScriptComponent Before = Scripts;

	FFakeEditorScripting Scripting;
	FHeadlessImGui Ui;
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Ui.Frame([&] { DrawDetailsPanel(Session, nullptr, &Scripting); });
	}
	// Both named classes, every frame; the entry without a class is not looked up. Drawing changes nothing.
	CHECK(Scripting.NumDescribes == 6);
	CHECK(Session.GetScene().GetRegistry().GetComponent<FScriptComponent>(Entity).Scripts == Before.Scripts);
	CHECK_FALSE(Session.HasUncommittedChanges());
}

TEST_CASE("The Details panel asks the C++ classes about an Actor component, and scripting about a Script component")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity("Both");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	Registry.AddComponent<FScriptComponent>(Entity).Scripts.push_back(FScriptEntry{"Game.Player", {}});
	Registry.AddComponent<FActorClassComponent>(Entity).Classes = {FScriptEntry{"Game.Player", {}},
																   FScriptEntry{"Door", {}}};
	Session.Select(Entity);

	FFakeEditorScripting Scripting;
	FFakeEditorScripting Gameplay;
	FHeadlessImGui Ui;
	Ui.Frame([&] { DrawDetailsPanel(Session, nullptr, &Scripting, &Gameplay); });
	CHECK(Scripting.NumDescribes == 1);
	CHECK(Gameplay.NumDescribes == 2);

	// Without them the saved values still show, and nothing is asked.
	Ui.Frame([&] { DrawDetailsPanel(Session, nullptr, &Scripting); });
	CHECK(Scripting.NumDescribes == 2);
	CHECK(Gameplay.NumDescribes == 2);
}

TEST_CASE("The script class picker lists the classes under a filter and picks the one clicked")
{
	FFakeEditorScripting Scripting;
	FHeadlessImGui Ui;
	std::string ClassName = "Game.Player";
	bool bOpen = true;
	bool bPicked = false;
	const auto Draw = [&]
	{
		ImGui::Begin("Host");
		if (bOpen)
		{
			ImGui::OpenPopup("Picker");
			bOpen = false;
		}
		if (ImGui::BeginPopup("Picker"))
		{
			bPicked |= DrawScriptClassPicker(Scripting, ClassName);
			ImGui::EndPopup();
		}
		ImGui::End();
	};
	Ui.Frame(Draw);
	Ui.Frame(Draw);
	ImGuiContext& Context = *ImGui::GetCurrentContext();
	REQUIRE(Context.OpenPopupStack.Size == 1);
	CHECK_FALSE(bPicked);

	// The filter comes first, then one line per class: click the first class, Game.Enemy.
	const ImGuiWindow* Popup = Context.OpenPopupStack[0].Window;
	REQUIRE(Popup != nullptr);
	const ImGuiStyle& Style = ImGui::GetStyle();
	const ImVec2 First(Popup->DC.CursorStartPos.x + 20.0f,
					   Popup->DC.CursorStartPos.y + ImGui::GetFrameHeight() + Style.ItemSpacing.y +
						   ImGui::GetTextLineHeight() * 0.5f);
	ImGui::GetIO().AddMousePosEvent(First.x, First.y);
	Ui.Frame(Draw);
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
	Ui.Frame(Draw);
	ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
	Ui.Frame(Draw);
	CHECK(bPicked);
	CHECK(ClassName == "Game.Enemy");
	CHECK(Context.OpenPopupStack.Size == 0);

	// With nothing loaded the picker says so, and nothing can be picked.
	Scripting.Classes.clear();
	bOpen = true;
	bPicked = false;
	Ui.Frame(Draw);
	Ui.Frame(Draw);
	CHECK(Context.OpenPopupStack.Size == 1);
	CHECK_FALSE(bPicked);
}
