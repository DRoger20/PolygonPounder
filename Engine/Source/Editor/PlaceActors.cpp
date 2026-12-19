#include "Editor/PlaceActors.h"

#include "Core/Log.h"
#include "Core/SceneSerializer.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"
#include "Gameplay/Actor.h"
#include "Gameplay/ClassRegistry.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>

namespace
{
FJson ToJson(const glm::vec3& Value)
{
	return FJson::array({Value.x, Value.y, Value.z});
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
} // namespace

std::vector<FPlaceableActor> GetPlaceableActors(const FClassRegistry& Classes)
{
	// The sun of new projects: from above, a little from the front and the left.
	const glm::quat SunRotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f)), glm::vec3(0.0f, 1.0f, 0.0f));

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
		{"Directional Light",
		 "Lights",
		 "Light from far away, such as the sun's, along the entity's -Z axis, with shadows",
		 FJson{{"Transform",
				FJson{{"Rotation", FJson::array({SunRotation.x, SunRotation.y, SunRotation.z, SunRotation.w})}}},
			   {"DirectionalLight", FJson::object()}},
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
		{"Ambient Sound",
		 "Audio",
		 "A sound that plays where it stands, from the start and over and over: set its Sound",
		 FJson{{"AudioSource", FJson{{"Loop", true}, {"PlayOnStart", true}}}},
		 0.0f},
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
	Transform["Position"] = ToJson(glm::vec3(0.0f, Actor.Lift, 0.0f));

	FJson Entity{{"Id", 0}, {"Name", Actor.Name}, {"Components", std::move(Components)}};
	return FJson{{"Format", FSceneSerializer::FormatName},
				 {"Version", FSceneSerializer::FormatVersion},
				 {"Entities", FJson::array({std::move(Entity)})}};
}

FEntity PlaceDocument(FEditorSession& Session,
					  const FJson& Document,
					  const glm::vec3& Offset,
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
			FJson& Transform = Components["Transform"];
			if (Transform.is_null())
			{
				Transform = FJson::object();
			}
			if (!Transform.is_object())
			{
				continue;
			}
			FJson& Position = Transform["Position"];
			if (Position.is_null())
			{
				Position = ToJson(Offset);
			}
			else if (Position.is_array() && Position.size() == 3 &&
					 std::all_of(
						 Position.begin(), Position.end(), [](const FJson& Value) { return Value.is_number(); }))
			{
				Position = ToJson(
					glm::vec3(Position[0].get<float>(), Position[1].get<float>(), Position[2].get<float>()) + Offset);
			}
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

FEntity
PlaceDocumentAndLog(FEditorSession& Session, const FJson& Document, const glm::vec3& Offset, const std::string& Source)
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
	const float CategoryWidth = ImGui::CalcTextSize("All Classes").x + ImGui::GetStyle().FramePadding.x * 4.0f;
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
