#include "Editor/PlaceActors.h"

#include "Core/Log.h"
#include "Core/SceneSerializer.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Gameplay/Actor.h"
#include "Gameplay/ClassRegistry.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>

namespace
{
/** Adds Offset to the vector under Name, which is 0 when it is missing. What is malformed stays as it is. */
template <typename TVector>
void MoveProperty(FJson& Component, const char* Name, const TVector& Offset)
{
	if (!Component.is_object())
	{
		return;
	}
	FJson& Value = Component[Name];
	if (Value.is_null())
	{
		Value = FJson::array();
		Value.insert(Value.end(), static_cast<size_t>(TVector::length()), 0.0f);
	}
	if (!Value.is_array() || Value.size() != static_cast<size_t>(TVector::length()) ||
		!std::all_of(Value.begin(), Value.end(), [](const FJson& Element) { return Element.is_number(); }))
	{
		return;
	}
	for (glm::length_t Index = 0; Index < TVector::length(); ++Index)
	{
		FJson& Element = Value[static_cast<size_t>(Index)];
		Element = Element.get<float>() + Offset[Index];
	}
}

/** Whether a document's Widget component hangs from its entity's place in the world (EWidgetSpace::World). */
bool IsInWorld(const FJson& Widget)
{
	const auto Space = Widget.is_object() ? Widget.find("Space") : Widget.end();
	return Space != Widget.end() && *Space == "World";
}

/** Moves an entity that has a Widget component on the screen, unless it stretches with it. */
void MoveWidget(FJson& Widget, const glm::vec2& Offset)
{
	const FJson Corner = FJson::array({0.0f, 0.0f});
	if (Widget.is_object() && Widget.value("AnchorMin", Corner) == Widget.value("AnchorMax", Corner))
	{
		MoveProperty(Widget, "Position", Offset);
	}
}

bool ContainsIgnoringCase(std::string_view Text, std::string_view Part)
{
	const auto Lower = [](char Character)
	{ return static_cast<char>(std::tolower(static_cast<unsigned char>(Character))); };
	return std::search(Text.begin(),
					   Text.end(),
					   Part.begin(),
					   Part.end(),
					   [&Lower](char A, char B) { return Lower(A) == Lower(B); }) != Text.end();
}

/** A shape of Unreal's Basic Shapes: a built-in mesh with a collider of its size, so it is solid. */
FPlaceableActor MakeShape(std::string Name, const char* Mesh, FJson Collider, float Lift)
{
	return {std::move(Name),
			"Shapes",
			"A built-in mesh, solid: add a RigidBody to make it fall",
			FJson{{"MeshRenderer", FJson{{"Mesh", Mesh}}}, {"Collider", std::move(Collider)}},
			Lift};
}

/** A widget in the middle of the screen, or where Widget's values put it, with the components that fill it. */
FPlaceableActor MakeWidget(std::string Name, std::string Tooltip, const FJson& Widget, FJson Components)
{
	const FJson Middle = FJson::array({0.5f, 0.5f});
	FJson Values{{"AnchorMin", Middle}, {"AnchorMax", Middle}, {"Alignment", Middle}};
	Values.update(Widget);
	Components["Widget"] = std::move(Values);
	return {std::move(Name), "User Interface", std::move(Tooltip), std::move(Components), 0.0f};
}

/** A text in the world, its feet at its entity's place, as high as it would be over somebody standing there. */
FPlaceableActor MakeNameTag()
{
	return {
		"Name Tag",
		"User Interface",
		"A text over a place in the world, such as a character's head: drag it onto the character in the Outliner to "
		"make it follow",
		FJson{
			{"Widget",
			 FJson{{"Space", "World"},
				   {"Alignment", FJson::array({0.5f, 1.0f})},
				   {"Size", FJson::array({300.0f, 40.0f})}}},
			{"TextBlock",
			 FJson{
				 {"Text", "Name"}, {"FontSize", 28.0f}, {"Justification", "Center"}, {"VerticalAlignment", "Bottom"}}}},
		2.0f};
}
} // namespace

std::vector<FPlaceableActor> GetPlaceableActors(const FClassRegistry& Classes)
{
	// The sun of new projects: from above, a little from the front and the left.
	const glm::quat SunRotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f)), glm::vec3(0.0f, 1.0f, 0.0f));

	// The sine, and cosine, of half the angle: what a quaternion that turns by a quarter has. Around -X, -Z points
	// down.
	const float HalfOfQuarterTurn = glm::one_over_root_two<float>();

	std::vector<FPlaceableActor> Actors = {
		{"Empty Actor",
		 "Basic",
		 "An entity with only a transform, to hold others, or C++ classes in an Actor component",
		 FJson::object(),
		 0.0f},
		{"Camera", "Basic", "A camera, at eye height", FJson{{"Camera", FJson::object()}}, 1.7f},
		{"Player Start",
		 "Basic",
		 "Where the game mode puts the player's pawn when the game starts, facing the way it faces",
		 FJson{{"Actor", FJson{{"Classes", FJson::array({FJson{{"Class", "PlayerStart"}}})}}}},
		 0.0f},
		{"World Settings",
		 "Basic",
		 "What this scene has other than the rest of the project: its own GameMode, or None for a menu",
		 FJson{{"WorldSettings", FJson::object()}},
		 0.0f},
		{"Directional Light",
		 "Lights",
		 "Light from far away, such as the sun's, along the entity's -Z axis, with shadows",
		 FJson{{"Transform",
				FJson{{"Rotation", FJson::array({SunRotation.x, SunRotation.y, SunRotation.z, SunRotation.w})}}},
			   {"DirectionalLight", FJson::object()}},
		 3.0f},
		{"Point Light",
		 "Lights",
		 "Light all around from where it stands, such as a lamp's or a torch's, with shadows. Its AttenuationRadius is "
		 "how far it reaches",
		 FJson{{"PointLight", FJson::object()}},
		 2.0f},
		{"Spot Light",
		 "Lights",
		 "Light in a cone along the entity's -Z axis, such as a headlight's or a stage light's, with shadows. It "
		 "points "
		 "down at first",
		 FJson{{"Transform", FJson{{"Rotation", FJson::array({-HalfOfQuarterTurn, 0.0f, 0.0f, HalfOfQuarterTurn})}}},
			   {"SpotLight", FJson::object()}},
		 3.0f},
		{"Environment",
		 "Lights",
		 "Light and a sky from an HDR panorama, which it needs: set its Map",
		 FJson{{"Environment", FJson::object()}},
		 3.0f},
		MakeShape("Cube", "builtin:Cube", FJson::object(), 0.5f),
		MakeShape("Sphere", "builtin:Sphere", FJson{{"Shape", "Sphere"}}, 0.5f),
		MakeShape("Plane", "builtin:Plane", FJson{{"Shape", "Mesh"}}, 0.0f),
		{"Box Trigger",
		 "Volumes",
		 "An invisible box that reports what enters and leaves it, without stopping it",
		 FJson{{"Collider", FJson{{"IsTrigger", true}}}},
		 0.5f},
		{"Sphere Trigger",
		 "Volumes",
		 "An invisible sphere that reports what enters and leaves it, without stopping it",
		 FJson{{"Collider", FJson{{"Shape", "Sphere"}, {"IsTrigger", true}}}},
		 0.5f},
		{"Nav Mesh Bounds Volume",
		 "Volumes",
		 "The box in which AI controllers find ways for their characters: put it around the ground they walk on, and "
		 "set "
		 "its Size. P shows where they can go",
		 FJson{{"NavMeshBounds", FJson::object()}},
		 0.0f},
		{"Ambient Sound",
		 "Audio",
		 "A sound that plays where it stands, from the start and over and over: set its Sound",
		 FJson{{"AudioSource", FJson{{"Loop", true}, {"PlayOnStart", true}}}},
		 0.0f},
		MakeWidget("Text",
				   "A text over the game: drag it in the viewport, and set what it says in its TextBlock",
				   FJson{{"Size", FJson::array({400.0f, 60.0f})}},
				   FJson{{"TextBlock",
						  FJson{{"Text", "Text"},
								{"FontSize", 40.0f},
								{"Justification", "Center"},
								{"VerticalAlignment", "Center"}}}}),
		MakeWidget("Image",
				   "A picture over the game, or without a texture a rectangle of its colour",
				   FJson{{"Size", FJson::array({200.0f, 200.0f})}},
				   FJson{{"Image", FJson::object()}}),
		MakeWidget(
			"Progress Bar",
			"A bar over the game that fills as the Percent of its ProgressBar goes from 0 to 1: health, or what has "
			"loaded",
			FJson{{"Size", FJson::array({400.0f, 32.0f})}},
			FJson{{"Image", FJson{{"Color", FJson::array({0.2f, 0.2f, 0.2f, 0.8f})}}},
				  {"ProgressBar",
				   FJson{{"Percent", 0.5f},
						 {"FillColor", FJson::array({0.1f, 0.35f, 0.75f, 1.0f})},
						 {"BorderPadding", FJson::array({4.0f, 4.0f})}}}}),
		MakeWidget(
			"Button",
			"A button over the game: clicks call its actor's OnClicked in C++, and OnButtonClicked of C# scripts "
			"on it or above it",
			FJson{{"Size", FJson::array({240.0f, 64.0f})}},
			FJson{{"Image", FJson{{"Color", FJson::array({0.1f, 0.35f, 0.75f, 1.0f})}}},
				  {"TextBlock",
				   FJson{{"Text", "Button"},
						 {"FontSize", 32.0f},
						 {"Justification", "Center"},
						 {"VerticalAlignment", "Center"}}},
				  {"Button",
				   FJson{{"HoveredColor", FJson::array({0.2f, 0.48f, 0.9f, 1.0f})},
						 {"PressedColor", FJson::array({0.06f, 0.24f, 0.55f, 1.0f})},
						 {"DisabledColor", FJson::array({0.3f, 0.3f, 0.3f, 0.6f})}}}}),
		MakeNameTag(),
		MakeWidget("Canvas Panel",
				   "A widget as large as the screen that shows nothing itself: put others below it in the Outliner to "
				   "show and hide them together",
				   FJson{{"AnchorMin", FJson::array({0.0f, 0.0f})},
						 {"AnchorMax", FJson::array({1.0f, 1.0f})},
						 {"Size", FJson::array({0.0f, 0.0f})}},
				   FJson::object()),
	};

	for (const UClass* Class : Classes.GetClasses())
	{
		if (Class->IsPlaceable() && Class->IsChildOf(AActor::StaticClass()) &&
			Class->GetName() != AActor::StaticClass()->GetName())
		{
			Actors.push_back({Class->GetName(),
							  PlaceActorCategories.back(),
							  Class->GetDescription(),
							  FJson{{"Actor", FJson{{"Classes", FJson::array({FJson{{"Class", Class->GetName()}}})}}}},
							  0.0f});
		}
	}
	return Actors;
}

FJson MakePlaceableDocument(const FPlaceableActor& Actor)
{
	FJson Components = Actor.Components.is_object() ? Actor.Components : FJson::object();
	FJson& Transform = Components["Transform"];
	if (!Transform.is_object())
	{
		Transform = FJson::object();
	}
	Transform["Position"] = FJson::array({0.0f, Actor.Lift, 0.0f});

	FJson Entity{{"Id", 0}, {"Name", Actor.Name}, {"Components", std::move(Components)}};
	return FJson{{"Format", FSceneSerializer::FormatName},
				 {"Version", FSceneSerializer::FormatVersion},
				 {"Entities", FJson::array({std::move(Entity)})}};
}

FEntity PlaceDocument(FEditorSession& Session,
					  const FJson& Document,
					  const FPlacementOffset& Offset,
					  std::string& OutError,
					  std::vector<std::string>& OutWarnings)
{
	// The roots move; their children go with them. What is malformed is left for the loader to report.
	FJson Moved = Document;
	std::string Name;
	const auto Entities = Moved.is_object() ? Moved.find("Entities") : Moved.end();
	if (Entities != Moved.end() && Entities->is_array())
	{
		for (FJson& Entity : *Entities)
		{
			const auto Parent = Entity.is_object() ? Entity.find("Parent") : Entity.end();
			if (!Entity.is_object() || (Parent != Entity.end() && !Parent->is_null()))
			{
				continue;
			}
			if (const auto Found = Entity.find("Name"); Name.empty() && Found != Entity.end() && Found->is_string())
			{
				Name = Found->get<std::string>();
			}
			FJson& Components = Entity["Components"];
			if (Components.is_null())
			{
				Components = FJson::object();
			}
			if (!Components.is_object())
			{
				continue;
			}
			if (const auto Widget = Components.find("Widget"); Widget != Components.end() && !IsInWorld(*Widget))
			{
				MoveWidget(*Widget, Offset.Widget);
				continue;
			}
			FJson& Transform = Components["Transform"];
			if (Transform.is_null())
			{
				Transform = FJson::object();
			}
			MoveProperty(Transform, "Position", Offset.World);
		}
	}

	Session.BeginEditGroup("Place " + (Name.empty() ? std::string("Prefab") : Name));
	const FEntity Root = Session.InstantiatePrefab(Moved, NullEntity, OutError, OutWarnings);
	Session.EndEditGroup();
	if (Root.IsNull() && OutError.empty())
	{
		OutError = "There is nothing in it to place";
	}
	return Root;
}

FEntity PlaceDocumentAndLog(FEditorSession& Session,
							const FJson& Document,
							const FPlacementOffset& Offset,
							const std::string& Source)
{
	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Root = PlaceDocument(Session, Document, Offset, Error, Warnings);
	if (!Error.empty())
	{
		PP_LOG(Editor, Error, "Cannot place %s: %s", Source.c_str(), Error.c_str());
	}
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", Source.c_str(), Warning.c_str());
	}
	return Root;
}

std::optional<FJson> FPlaceActorsPanel::Draw(const FClassRegistry& Classes)
{
	std::optional<FJson> Clicked;
	if (!ImGui::Begin(PlaceActorsPanelName))
	{
		ImGui::End();
		return Clicked;
	}
	ImGui::SetNextItemWidth(-1.0f);
	EditorInputText("##Search", Search, ImGuiInputTextFlags_None, "Search");
	ImGui::SetItemTooltip("Searches every category");

	// The categories down the left, as Unreal's tabs are, and what the chosen one has to their right.
	const std::vector<FPlaceableActor> Actors = GetPlaceableActors(Classes);
	float CategoryWidth = 0.0f;
	for (const char* Name : PlaceActorCategories)
	{
		CategoryWidth = std::max(CategoryWidth, ImGui::CalcTextSize(Name).x);
	}
	CategoryWidth += ImGui::GetStyle().FramePadding.x * 4.0f;
	ImGui::BeginGroup();
	for (const char* Name : PlaceActorCategories)
	{
		if (ImGui::Selectable(
				Name, Search.empty() && Category == Name, ImGuiSelectableFlags_None, ImVec2(CategoryWidth, 0.0f)))
		{
			Category = Name;
			Search.clear();
		}
	}
	ImGui::EndGroup();
	ImGui::SameLine();
	ImGui::BeginGroup();
	bool bAny = false;
	for (const FPlaceableActor& Actor : Actors)
	{
		if (Search.empty() ? Actor.Category != Category : !ContainsIgnoringCase(Actor.Name, Search))
		{
			continue;
		}
		bAny = true;
		ImGui::PushID(Actor.Category.c_str());
		if (ImGui::Selectable(Actor.Name.c_str()))
		{
			Clicked = MakePlaceableDocument(Actor);
		}
		if (!Actor.Tooltip.empty())
		{
			ImGui::SetItemTooltip("%s", Actor.Tooltip.c_str());
		}
		if (ImGui::BeginDragDropSource())
		{
			const std::string Payload = WriteJson(MakePlaceableDocument(Actor), false);
			ImGui::SetDragDropPayload(EditorDragPlaceActor, Payload.data(), Payload.size());
			ImGui::TextUnformatted(Actor.Name.c_str());
			ImGui::EndDragDropSource();
		}
		ImGui::PopID();
	}
	if (!bAny)
	{
		ImGui::TextDisabled(Search.empty() ? "Nothing here" : "Nothing found");
	}
	ImGui::EndGroup();
	ImGui::End();
	return Clicked;
}
