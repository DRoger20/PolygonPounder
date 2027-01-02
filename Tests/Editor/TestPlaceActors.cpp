#include "../LogCapture.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/SceneSerializer.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Editor/PlaceActors.h"
#include "Gameplay/Character.h"
#include "Gameplay/ClassRegistry.h"
#include "HeadlessImGui.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
/** A session over the engine's types, with the built-in meshes and textures that the shapes and effects use. */
struct FPlaceFixture
{
	FTypeRegistry Types;
	FAssetManager Assets{std::filesystem::path()};
	std::unique_ptr<FEditorSession> Session;

	FPlaceFixture()
	{
		RegisterEngineTypes(Types);
		REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 1));
		REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Sphere", 2));
		REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Plane", 3));
		REQUIRE(Assets.Register(EAssetType::Texture, "builtin:Smoke", 4));
		REQUIRE(Assets.Register(EAssetType::Landscape, "builtin:Landscape", 5));
		Session = std::make_unique<FEditorSession>(Types, &Assets);
	}

	FRegistry& GetRegistry() { return Session->GetScene().GetRegistry(); }

	glm::vec3 GetPosition(FEntity Entity) { return GetRegistry().GetComponent<FTransformComponent>(Entity).Position; }
};

const FPlaceableActor* FindActor(const std::vector<FPlaceableActor>& Actors, std::string_view Name)
{
	const auto Found =
		std::find_if(Actors.begin(), Actors.end(), [Name](const FPlaceableActor& Actor) { return Actor.Name == Name; });
	return Found != Actors.end() ? &*Found : nullptr;
}

bool Near(const glm::vec3& A, const glm::vec3& B)
{
	return glm::length(A - B) < 1e-4f;
}

size_t CountEntities(const FScene& Scene)
{
	size_t Count = 0;
	Scene.GetRegistry().ForEach<FTransformComponent>([&Count](FEntity, const FTransformComponent&) { ++Count; });
	return Count;
}
} // namespace

TEST_CASE("The Place Actors panel offers the engine's entities and the placeable actor classes, by category")
{
	const FClassRegistry Classes;
	const std::vector<FPlaceableActor> Actors = GetPlaceableActors(Classes);
	for (const char* Name : {"Empty Actor",
							 "Camera",
							 "Player Start",
							 "Directional Light",
							 "Environment",
							 "Fog",
							 "Cube",
							 "Sphere",
							 "Plane",
							 "Box Trigger",
							 "Sphere Trigger",
							 "Ambient Sound",
							 "Text",
							 "Image",
							 "Progress Bar",
							 "Button",
							 "Name Tag",
							 "Canvas Panel",
							 "PlayerStart",
							 "Pawn",
							 "DefaultPawn",
							 "Character",
							 "World Settings",
							 "Nav Mesh Bounds Volume",
							 "Streamed Level",
							 "Point Light",
							 "Spot Light",
							 "Particle System",
							 "Fire",
							 "Smoke",
							 "Sparks",
							 "Explosion",
							 "Debris",
							 "Trail",
							 "Rain"})
	{
		CHECK_MESSAGE(FindActor(Actors, Name) != nullptr, Name);
	}
	// Not AActor itself, which is the empty actor; not the classes the game makes itself, nor components.
	for (const char* Name : {"Actor",
							 "GameModeBase",
							 "Controller",
							 "PlayerController",
							 "AIController",
							 "InputComponent",
							 "CharacterMovementComponent",
							 "GameInstance",
							 "SaveGame"})
	{
		CHECK_MESSAGE(FindActor(Actors, Name) == nullptr, Name);
	}
	for (const FPlaceableActor& Actor : Actors)
	{
		CHECK_MESSAGE(std::any_of(PlaceActorCategories.begin(),
								  PlaceActorCategories.end(),
								  [&Actor](const char* Category) { return Actor.Category == Category; }),
					  Actor.Name);
		CHECK(Actor.Components.is_object());
	}
	const FPlaceableActor* Character = FindActor(Actors, "Character");
	REQUIRE(Character != nullptr);
	CHECK(Character->Category == "All Classes");
	CHECK(Character->Tooltip == ACharacter::StaticClass()->GetDescription());
	CHECK(FindActor(Actors, "Cube")->Category == "Shapes");
	CHECK(FindActor(Actors, "Cube")->Lift == 0.5f);
}

TEST_CASE(
	"Everything the Place Actors panel offers places as one undo step, standing where it is put, without warnings")
{
	FPlaceFixture Fixture;
	FEditorSession& Session = *Fixture.Session;
	const FClassRegistry Classes;
	const glm::vec3 Ground(2.0f, 0.0f, -3.0f);
	for (const FPlaceableActor& Actor : GetPlaceableActors(Classes))
	{
		CAPTURE(Actor.Name);
		std::string Error;
		std::vector<std::string> Warnings;
		const size_t Before = CountEntities(Session.GetScene());
		const FEntity Placed = PlaceDocument(Session, MakePlaceableDocument(Actor), {Ground, {}}, Error, Warnings);
		CHECK(Error.empty());
		for (const std::string& Warning : Warnings)
		{
			FAIL_CHECK(Warning);
		}
		REQUIRE_FALSE(Placed.IsNull());
		CHECK(CountEntities(Session.GetScene()) == Before + 1 + Actor.Children.size());
		CHECK(Session.GetSelection() == Placed);
		CHECK(Fixture.GetRegistry().GetComponent<FNameComponent>(Placed).Name == Actor.Name);
		// Widgets are on the screen, not in the world, but for the one that is there.
		const FWidgetComponent* Widget = Fixture.GetRegistry().FindComponent<FWidgetComponent>(Placed);
		CHECK((Widget != nullptr) == (Actor.Category == "User Interface"));
		const bool bOnScreen = Widget != nullptr && Widget->Space == EWidgetSpace::Screen;
		CHECK(bOnScreen == (Widget != nullptr && Actor.Name != "Name Tag"));
		CHECK(Near(Fixture.GetPosition(Placed),
				   bOnScreen ? glm::vec3(0.0f) : Ground + glm::vec3(0.0f, Actor.Lift, 0.0f)));
		CHECK(Session.GetUndoDescription() == "Place " + Actor.Name);
	}

	// What they are made of.
	const FScene& Scene = Session.GetScene();
	const FRegistry& Registry = Scene.GetRegistry();
	const FEntity Cube = Scene.FindEntityByName("Cube");
	REQUIRE(Registry.HasComponent<FMeshRendererComponent>(Cube));
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Cube).MeshId == 1u);
	REQUIRE(Registry.HasComponent<FColliderComponent>(Cube));
	CHECK(Registry.GetComponent<FColliderComponent>(Cube).Shape == EColliderShape::Box);
	CHECK_FALSE(Registry.HasComponent<FRigidBodyComponent>(Cube));
	const FEntity Sphere = Scene.FindEntityByName("Sphere");
	CHECK(Registry.GetComponent<FMeshRendererComponent>(Sphere).MeshId == 2u);
	CHECK(Registry.GetComponent<FColliderComponent>(Sphere).Shape == EColliderShape::Sphere);
	CHECK(Registry.GetComponent<FColliderComponent>(Scene.FindEntityByName("Plane")).Shape == EColliderShape::Mesh);
	const FEntity Trigger = Scene.FindEntityByName("Sphere Trigger");
	CHECK(Registry.GetComponent<FColliderComponent>(Trigger).bIsTrigger);
	CHECK_FALSE(Registry.HasComponent<FMeshRendererComponent>(Trigger));
	const FEntity Start = Scene.FindEntityByName("Player Start");
	REQUIRE(Registry.HasComponent<FActorClassComponent>(Start));
	REQUIRE(Registry.GetComponent<FActorClassComponent>(Start).Classes.size() == 1);
	CHECK(Registry.GetComponent<FActorClassComponent>(Start).Classes[0].ClassName == "PlayerStart");
	const FEntity Light = Scene.FindEntityByName("Directional Light");
	CHECK(Registry.HasComponent<FDirectionalLightComponent>(Light));
	// It shines down.
	const glm::quat Rotation = Registry.GetComponent<FTransformComponent>(Light).Rotation;
	CHECK((Rotation * glm::vec3(0.0f, 0.0f, -1.0f)).y < -0.5f);
	const FEntity PointLight = Scene.FindEntityByName("Point Light");
	CHECK(Registry.HasComponent<FPointLightComponent>(PointLight));
	// Above the ground, straight down onto it.
	const FEntity SpotLight = Scene.FindEntityByName("Spot Light");
	CHECK(Registry.HasComponent<FSpotLightComponent>(SpotLight));
	CHECK(Near(Registry.GetComponent<FTransformComponent>(SpotLight).Rotation * glm::vec3(0.0f, 0.0f, -1.0f),
			   glm::vec3(0.0f, -1.0f, 0.0f)));
	for (const FEntity Lamp : {PointLight, SpotLight})
	{
		CHECK(Fixture.GetPosition(Lamp).y > 1.5f);
	}
	// Its middle is on the ground it is put on, so that it goes some way up and down from there.
	const FEntity NavMeshBounds = Scene.FindEntityByName("Nav Mesh Bounds Volume");
	REQUIRE(Registry.HasComponent<FNavMeshBoundsComponent>(NavMeshBounds));
	CHECK(Registry.GetComponent<FNavMeshBoundsComponent>(NavMeshBounds).Size.y > 2.0f);
	const FEntity Sound = Scene.FindEntityByName("Ambient Sound");
	CHECK(Registry.GetComponent<FAudioSourceComponent>(Sound).bLoop);
	const FAudioSourceComponent& Music = Registry.GetComponent<FAudioSourceComponent>(Scene.FindEntityByName("Music"));
	CHECK(Music.Group == ESoundGroup::Music);
	CHECK_FALSE(Music.bSpatial);
	CHECK(Registry.HasComponent<FReverbZoneComponent>(Scene.FindEntityByName("Reverb Volume")));

	const FEntity Fire = Scene.FindEntityByName("Fire");
	REQUIRE(Registry.HasComponent<FParticleSystemComponent>(Fire));
	CHECK(Registry.GetComponent<FParticleSystemComponent>(Fire).TextureId == 4u);
	REQUIRE(Scene.GetChildren(Fire).size() == 3);
	const FEntity Smoke = Scene.GetChildren(Fire)[0];
	CHECK(Registry.GetComponent<FNameComponent>(Smoke).Name == "Smoke");
	CHECK(Registry.GetComponent<FParticleSystemComponent>(Smoke).bLit);
	CHECK(Near(Fixture.GetPosition(Smoke), glm::vec3(0.0f, 1.4f, 0.0f)));
	CHECK(Registry.HasComponent<FPointLightComponent>(Scene.GetChildren(Fire)[2]));
	// All of an explosion plays once, and then it goes as a whole.
	const FEntity Explosion = Scene.FindEntityByName("Explosion");
	REQUIRE(Scene.GetChildren(Explosion).size() == 3);
	CHECK(Registry.GetComponent<FParticleSystemComponent>(Explosion).bDestroyWhenFinished);
	for (const FEntity Part :
		 {Explosion, Scene.GetChildren(Explosion)[0], Scene.GetChildren(Explosion)[1], Scene.GetChildren(Explosion)[2]})
	{
		CHECK_FALSE(Registry.GetComponent<FParticleSystemComponent>(Part).bLoop);
		CHECK(Registry.GetComponent<FParticleSystemComponent>(Part).SpawnRate == 0.0f);
		CHECK(Registry.GetComponent<FParticleSystemComponent>(Part).BurstCount > 0);
	}

	const FEntity Text = Scene.FindEntityByName("Text");
	CHECK(Registry.GetComponent<FTextBlockComponent>(Text).Text == "Text");
	CHECK(Registry.HasComponent<FImageComponent>(Scene.FindEntityByName("Image")));
	const FEntity Bar = Scene.FindEntityByName("Progress Bar");
	REQUIRE(Registry.HasComponent<FProgressBarComponent>(Bar));
	CHECK(Registry.GetComponent<FProgressBarComponent>(Bar).Percent == 0.5f);
	CHECK(Registry.HasComponent<FImageComponent>(Bar));
	const FEntity Button = Scene.FindEntityByName("Button");
	REQUIRE(Registry.HasComponent<FButtonComponent>(Button));
	CHECK(Registry.HasComponent<FImageComponent>(Button));
	CHECK(Registry.GetComponent<FTextBlockComponent>(Button).Text == "Button");
	const FWidgetComponent& Canvas = Registry.GetComponent<FWidgetComponent>(Scene.FindEntityByName("Canvas Panel"));
	CHECK(Canvas.AnchorMax - Canvas.AnchorMin == glm::vec2(1.0f));
	CHECK(Canvas.Size == glm::vec2(0.0f));

	// Each was one step.
	const size_t All = CountEntities(Scene);
	REQUIRE(Session.Undo());
	CHECK(CountEntities(Session.GetScene()) == All - 1);
}

TEST_CASE("Placing a document moves its roots and not their children, and refuses what is no scene")
{
	FPlaceFixture Fixture;
	FEditorSession& Session = *Fixture.Session;
	const std::optional<FJson> Document = ParseJson(R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Root", "Components": { "Transform": { "Position": [1, 2, 3] } } },
		{ "Id": 1, "Name": "Child", "Parent": 0, "Components": { "Transform": { "Position": [0, 1, 0] } } },
		{ "Id": 2, "Name": "Bare" },
		{ "Id": 3, "Name": "Odd", "Components": { "Transform": { "Position": "up" } } } ] })");
	REQUIRE(Document.has_value());
	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Root = PlaceDocument(Session, *Document, {glm::vec3(10.0f, 0.0f, 0.0f), {}}, Error, Warnings);
	CHECK(Error.empty());
	REQUIRE_FALSE(Root.IsNull());
	const FScene& Scene = Session.GetScene();
	CHECK(Root == Scene.FindEntityByName("Root"));
	CHECK(Session.GetSelection() == Root);
	CHECK(Session.GetUndoDescription() == "Place Root");
	CHECK(Near(Fixture.GetPosition(Root), glm::vec3(11.0f, 2.0f, 3.0f)));
	CHECK(Near(Fixture.GetPosition(Scene.FindEntityByName("Child")), glm::vec3(0.0f, 1.0f, 0.0f)));
	CHECK(Near(Fixture.GetPosition(Scene.FindEntityByName("Bare")), glm::vec3(10.0f, 0.0f, 0.0f)));
	// A malformed position is the loader's to report; the entity keeps the default.
	REQUIRE(Warnings.size() == 1);
	CHECK(Warnings[0].find("Odd") != std::string::npos);
	CHECK(Near(Fixture.GetPosition(Scene.FindEntityByName("Odd")), glm::vec3(0.0f)));
	REQUIRE(Session.Undo());
	CHECK(CountEntities(Session.GetScene()) == 0);

	// Nothing changes for what cannot be placed.
	for (const char* Text :
		 {R"("not a scene")", R"({ "Format": "Other", "Version": 2, "Entities": [] })", R"([1, 2, 3])"})
	{
		CAPTURE(Text);
		Error.clear();
		CHECK(PlaceDocument(Session, *ParseJson(Text), {}, Error, Warnings).IsNull());
		CHECK_FALSE(Error.empty());
		CHECK(CountEntities(Session.GetScene()) == 0);
		CHECK_FALSE(Session.CanUndo());
	}
	Error.clear();
	const std::optional<FJson> Empty =
		ParseJson(R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [] })");
	CHECK(PlaceDocument(Session, *Empty, {}, Error, Warnings).IsNull());
	CHECK(Error == "There is nothing in it to place");
	CHECK_FALSE(Session.CanUndo());
}

TEST_CASE("Widgets are placed on the screen, unless they stretch with it, and in the world if they are there")
{
	FPlaceFixture Fixture;
	FEditorSession& Session = *Fixture.Session;
	const std::optional<FJson> Document = ParseJson(R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Score", "Components": { "Widget": { "AnchorMin": [0.5, 0.5], "AnchorMax": [0.5, 0.5],
			"Position": [1, 2] }, "Transform": { "Position": [1, 2, 3] } } },
		{ "Id": 1, "Name": "Icon", "Parent": 0, "Components": { "Widget": { "Position": [5, 5] } } },
		{ "Id": 2, "Name": "Bare", "Components": { "Widget": {} } },
		{ "Id": 3, "Name": "Bar", "Components": { "Widget": { "AnchorMax": [1, 0], "Position": [3, 4] } } },
		{ "Id": 4, "Name": "Odd", "Components": { "Widget": { "Position": [1, "two"] } } },
		{ "Id": 5, "Name": "Tag", "Components": { "Widget": { "Space": "World", "Position": [0, -5] },
			"Transform": { "Position": [0, 2, 0] } } } ] })");
	REQUIRE(Document.has_value());
	std::string Error;
	std::vector<std::string> Warnings;
	const FPlacementOffset Offset{glm::vec3(10.0f), glm::vec2(100.0f, -50.0f)};
	REQUIRE_FALSE(PlaceDocument(Session, *Document, Offset, Error, Warnings).IsNull());
	const auto Get = [&Session](const char* Name) -> const FWidgetComponent&
	{
		const FScene& Scene = Session.GetScene();
		return Scene.GetRegistry().GetComponent<FWidgetComponent>(Scene.FindEntityByName(Name));
	};
	CHECK(Get("Score").Position == glm::vec2(101.0f, -48.0f));
	CHECK(Near(Fixture.GetPosition(Session.GetScene().FindEntityByName("Score")), glm::vec3(1.0f, 2.0f, 3.0f)));
	CHECK(Get("Icon").Position == glm::vec2(5.0f));
	CHECK(Get("Bare").Position == glm::vec2(100.0f, -50.0f));
	CHECK(Get("Bar").Position == glm::vec2(3.0f, 4.0f));
	CHECK(Get("Odd").Position == glm::vec2(0.0f));
	CHECK(Get("Tag").Position == glm::vec2(0.0f, -5.0f));
	CHECK(Near(Fixture.GetPosition(Session.GetScene().FindEntityByName("Tag")), glm::vec3(10.0f, 12.0f, 10.0f)));
	REQUIRE(Warnings.size() == 1);
	CHECK(Warnings[0].find("Odd") != std::string::npos);
}

TEST_CASE("The Place Actors panel shows a category's actors or what a search finds, and clicks and drags them")
{
	FHeadlessImGui Ui(ImVec2(900.0f, 600.0f));
	const FClassRegistry Classes;
	FPlaceActorsPanel Panel;
	std::optional<FJson> Clicked;
	std::string Dropped;
	const auto Draw = [&]
	{
		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(400.0f, 560.0f));
		if (std::optional<FJson> Document = Panel.Draw(Classes))
		{
			Clicked = std::move(Document);
		}
		ImGui::SetNextWindowPos(ImVec2(500.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(300.0f, 300.0f));
		ImGui::Begin("Target");
		ImGui::InvisibleButton("##Area", ImVec2(250.0f, 250.0f));
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragPlaceActor))
			{
				Dropped.assign(static_cast<const char*>(Payload->Data), static_cast<size_t>(Payload->DataSize));
			}
			ImGui::EndDragDropTarget();
		}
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
	// Moves the mouse down a column of the panel until it hovers the item.
	const auto Find = [&](float X, ImGuiID Id) -> std::optional<ImVec2>
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(PlaceActorsPanelName);
		REQUIRE(Window != nullptr);
		for (float Y = Window->Pos.y; Y < Window->Pos.y + Window->Size.y; Y += 4.0f)
		{
			Move(ImVec2(X, Y));
			if (ImGui::GetCurrentContext()->HoveredId == Id)
			{
				return ImVec2(X, Y);
			}
		}
		return std::nullopt;
	};
	const auto FindActor = [&](const char* Category, const char* Name)
	{
		const ImGuiWindow* Window = ImGui::FindWindowByName(PlaceActorsPanelName);
		return Find(250.0f, ImHashStr(Name, 0, ImHashStr(Category, 0, Window->ID)));
	};
	const auto Click = [&](const ImVec2& Position)
	{
		Move(Position);
		SetButton(true);
		SetButton(false);
	};
	Ui.Frame(Draw);
	Ui.Frame(Draw);

	// Basic first.
	CHECK(Panel.GetCategory() == "Basic");
	CHECK(FindActor("Basic", "Camera").has_value());
	CHECK_FALSE(FindActor("Shapes", "Cube").has_value());

	// A category down the left.
	const std::optional<ImVec2> Shapes =
		Find(20.0f, ImHashStr("Shapes", 0, ImGui::FindWindowByName(PlaceActorsPanelName)->ID));
	REQUIRE(Shapes.has_value());
	Click(*Shapes);
	CHECK(Panel.GetCategory() == "Shapes");
	CHECK_FALSE(FindActor("Basic", "Camera").has_value());

	// A click gives what to place.
	const std::optional<ImVec2> Cube = FindActor("Shapes", "Cube");
	REQUIRE(Cube.has_value());
	CHECK_FALSE(Clicked.has_value());
	Click(*Cube);
	REQUIRE(Clicked.has_value());
	CHECK(WriteJson(*Clicked) == WriteJson(MakePlaceableDocument(*::FindActor(GetPlaceableActors(Classes), "Cube"))));

	// A search looks in every category, whatever the case.
	Panel.SetSearch("LIGHT");
	Ui.Frame(Draw);
	CHECK_FALSE(FindActor("Shapes", "Cube").has_value());
	const std::optional<ImVec2> Light = FindActor("Lights", "Directional Light");
	REQUIRE(Light.has_value());

	// Dragged, it carries its document.
	Move(*Light);
	SetButton(true);
	Move(ImVec2(Light->x + 30.0f, Light->y));
	Move(ImVec2(600.0f, 100.0f));
	Move(ImVec2(610.0f, 110.0f));
	SetButton(false);
	Ui.Frame(Draw);
	REQUIRE_FALSE(Dropped.empty());
	const std::optional<FJson> Document = ParseJson(Dropped);
	REQUIRE(Document.has_value());
	CHECK((*Document)["Entities"][0]["Name"] == "Directional Light");

	// Picking a category ends the search.
	Click(*Shapes);
	CHECK(FindActor("Shapes", "Cube").has_value());
}

TEST_CASE("A class is placed by its name, if it can be")
{
	const FClassRegistry Classes;
	const std::optional<FPlaceableActor> Pawn = FindPlaceableClass(Classes, "Character");
	REQUIRE(Pawn.has_value());
	CHECK(Pawn->Name == "Character");
	CHECK(MakePlaceableDocument(*Pawn)["Entities"][0]["Components"]["Actor"]["Classes"][0]["Class"] == "Character");
	CHECK_FALSE(FindPlaceableClass(Classes, "GameModeBase").has_value());
	CHECK_FALSE(FindPlaceableClass(Classes, "ActorComponent").has_value());
	CHECK_FALSE(FindPlaceableClass(Classes, "Nobody").has_value());
}
