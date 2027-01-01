#pragma once

#include "Core/LandscapeTools.h"
#include "Editor/EditorSession.h"
#include "Editor/EntityVisuals.h"

#include <glm/glm.hpp>

#include <optional>
#include <span>
#include <string>
#include <vector>

class FAssetManager;

/*
 * Making and changing the ground of a scene (FLandscapeComponent), for the Landscape panel, the mouse in the viewport
 * and the agent API alike.
 */

/** The ground that is meant when nobody says which: that of the selected entity, or the scene's first. Else null. */
FEntity FindLandscapeEntity(const FEditorSession& Session);

/** The ground of an entity, or null. */
std::shared_ptr<const FLandscape> GetLandscapeOf(const FEditorSession& Session, FEntity Entity);

/**
 * Makes ground with a file of its own, "Landscapes/<Name>.landscape" in the project or with a number after the name,
 * and a solid entity with it at Position, as one undo step that selects it. Undoing leaves the file there. NullEntity
 * with OutError set, changing nothing, while playing or if the file cannot be written.
 */
FEntity CreateLandscape(FEditorSession& Session,
						FAssetManager& Assets,
						const std::string& Name,
						const std::shared_ptr<const FLandscape>& Ground,
						const glm::vec3& Position,
						std::string& OutError);

/**
 * Gives an entity's landscape another ground (FEditorSession::ChangeLandscape, uncommitted). If it is the engine's own,
 * which others have too, the entity gets a file as CreateLandscape makes it first. False with OutError set if that is
 * not possible.
 */
bool ChangeLandscapeOf(FEditorSession& Session,
					   FAssetManager& Assets,
					   FEntity Entity,
					   std::shared_ptr<const FLandscape> Ground,
					   std::string_view Description,
					   std::string& OutError);

/** A place of the world as seen from above, along X and Z, in the space of a landscape with this world matrix. */
glm::vec2 ToLandscapeSpace(const glm::mat4& World, const glm::vec2& Place);

/** A brush whose lengths and heights are those of the world, for a landscape with this world matrix. */
FLandscapeBrush ToLandscapeSpace(const glm::mat4& World, const FLandscapeBrush& Brush);

/**
 * Changes the ground where the mouse points, for as long as its button is held, as Unreal's landscape mode does. The
 * Landscape panel says how, and the viewport uses it.
 */
class FLandscapeSculptor
{
public:
	/**
	 * What it does, with lengths of the world. Its Amount is found from Speed or Strength, and the Height of Flatten is
	 * that of the ground where a stroke begins.
	 */
	FLandscapeBrush Brush;
	/** For Raise, Lower and Noise: metres per second. */
	float Speed = 5.0f;
	/** For the others, from 0 to 1: how fast they do it, 1 being at once. */
	float Strength = 0.5f;
	/** While it is true, the left button in the viewport changes the ground instead of selecting. */
	bool bActive = false;

	/** True if it is active and there is ground to change, which cannot be while a game plays. */
	bool IsUsable(const FEditorSession& Session) const;

	/** Points it at where a line of the world meets the ground (FindLandscapeEntity's), if it does. */
	void PointAt(const FEditorSession& Session, const glm::vec3& Origin, const glm::vec3& Direction);

	/**
	 * Changes the ground where it points, as much as is due in this time, from where it was before in this stroke.
	 * bOpposite lowers what Raise raises, and the other way round. False, with OutError set, if the ground cannot be
	 * changed.
	 */
	bool
	Stroke(FEditorSession& Session, FAssetManager& Assets, float DeltaSeconds, bool bOpposite, std::string& OutError);
	/** The button is up. */
	void EndStroke();

	/** The edge of the brush on the ground, and (faint) of where it is at its strongest. Nothing beside the ground. */
	std::vector<FWorldLine> GetOutline(const FEditorSession& Session) const;

	/** A radius as large as brushes are. */
	void SetRadius(float Radius);

private:
	/** Where it points, in the space of the ground. */
	std::optional<glm::vec3> Place;
	/** Where the last frame of the stroke was. */
	std::optional<glm::vec2> LastPlace;
	/** While a stroke of Flatten goes on. */
	std::optional<float> FlattenHeight;
};
