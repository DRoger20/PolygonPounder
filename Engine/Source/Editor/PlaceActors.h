#pragma once

#include "Core/Json.h"
#include "Core/Scene.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FClassRegistry;
class FEditorSession;

/** Something the Place Actors panel puts into the scene, after Unreal's: an entity with its components. */
struct FPlaceableActor
{
	/** What the panel calls it, and the name of the entity. */
	std::string Name;
	/** One of PlaceActorCategories. */
	std::string Category;
	std::string Tooltip;
	/** The entity's components as scenes store them (FSceneSerializer), the Transform's position aside. */
	FJson Components = FJson::object();
	/** How far above the point it is placed at its origin goes, so that it stands there: half a cube. */
	float Lift = 0.0f;
	/** Entities below it, whose Lift is above it. Category and Tooltip mean nothing for them. */
	std::vector<FPlaceableActor> Children = {};
};

/** The categories of the Place Actors panel, in its order. The last lists the game's actor classes and the engine's. */
inline constexpr std::array<const char*, 8> PlaceActorCategories = {
	"Basic", "Lights", "Shapes", "Visual Effects", "Volumes", "Audio", "User Interface", "All Classes"};

/**
 * What the Place Actors panel offers: the engine's entities (an empty actor, a camera, a player start, lights, the
 * built-in shapes with colliders, particle systems from fire to rain, trigger volumes, an ambient sound, the widgets of
 * a user interface), then under "All Classes" an entity running each placeable actor class of Classes
 * (UClass::IsPlaceable) but AActor itself, which is the empty actor.
 */
std::vector<FPlaceableActor> GetPlaceableActors(const FClassRegistry& Classes);

/** An entity that runs the actor class of that name; nothing if there is none or it is not placeable. */
std::optional<FPlaceableActor> FindPlaceableClass(const FClassRegistry& Classes, std::string_view ClassName);

/** The prefab document of Actor and its children, standing at the origin: its position is Lift above it. */
FJson MakePlaceableDocument(const FPlaceableActor& Actor);

/** The components of solid ground whose landscape has this reference, for FPlaceableActor::Components. */
FJson MakeLandscapeComponents(const std::string& Reference);

/** How far what is placed moves from where its document has it. */
struct FPlacementOffset
{
	/** In the world, in metres. */
	glm::vec3 World{0.0f};
	/**
	 * On the screen, in widget units, for roots that are widgets on it. Those that stretch with the screen stay as they
	 * are, and those in the world (EWidgetSpace) are moved there.
	 */
	glm::vec2 Widget{0.0f};
};

/** What the undo step of placing a document is called: "Place <the first root's name>". */
std::string GetPlaceDescription(const FJson& Document);

/**
 * Adds a prefab document to the session's scene with its roots moved by Offset, as one undo step
 * (GetPlaceDescription), and selects the roots, of which it returns the first. On failure returns null with OutError
 * saying why, and changes nothing. Problems that did not stop it are in OutWarnings.
 */
FEntity PlaceDocument(FEditorSession& Session,
					  const FJson& Document,
					  const FPlacementOffset& Offset,
					  std::string& OutError,
					  std::vector<std::string>& OutWarnings);

/** PlaceDocument, logging (under Editor) why it failed and what it warned about. Source names the document there. */
FEntity PlaceDocumentAndLog(FEditorSession& Session,
							const FJson& Document,
							const FPlacementOffset& Offset,
							const std::string& Source);

/**
 * The Place Actors panel: what GetPlaceableActors offers, by category, with a search box that looks through all of
 * them. Drag one onto the viewport to place it there (the payload is EditorDragPlaceActor, MakePlaceableDocument's
 * document as text), or click it to place it where the viewport looks.
 */
class FPlaceActorsPanel
{
public:
	/** Draws the panel. Returns the document of the one that was clicked, to place where the viewport looks. */
	std::optional<FJson> Draw(const FClassRegistry& Classes);

	/** The category shown when nothing is searched for. */
	const std::string& GetCategory() const { return Category; }
	void SetCategory(std::string InCategory) { Category = std::move(InCategory); }

	/** Only those whose name contains it, whatever the case, from every category. Empty for the category's. */
	void SetSearch(std::string Text) { Search = std::move(Text); }

private:
	std::string Category = PlaceActorCategories[0];
	std::string Search;
};
