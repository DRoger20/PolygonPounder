#pragma once

#include "Editor/EditorSession.h"
#include "Editor/TransformGizmo.h"
#include "Graphics/Renderer.h"

#include <glm/glm.hpp>

#include <vector>

/*
 * What is done with all selected entities at once, where that takes more than the document knows (FEditorSession): how
 * large things are, and where they are in a view.
 */

/** True if an entity's Transform says where it is: it says nothing about widgets on the screen. */
bool HasPlaceInWorld(const FScene& Scene, FEntity Entity);

/**
 * Puts the selected entities into a group (FEditorSession::GroupEntities), which stands below their middle: that of
 * their meshes, at the height of the lowest, or without any or a Renderer, of the entities themselves. NullEntity if
 * nothing is selected.
 */
FEntity GroupSelection(FEditorSession& Session, const FRenderer* Renderer);

/**
 * Moves each of the selected entities, with what is below it in the hierarchy, straight up or down until its meshes
 * stand on what is below their middle (FRenderer::Raycast), as one undo step: the lowest first, so that a pile stays
 * one. Without meshes it is the entity itself that is put there. What has nothing below it stays, which is logged if it
 * is so for all of them. Returns how many have something.
 */
size_t SnapSelectionToFloor(FEditorSession& Session, const FRenderer& Renderer);

/**
 * The entities whose middle is within a rectangle of a view's image of ImageSize pixels, whatever is in front of them:
 * those with a mesh, and those that have one of the view's icons.
 */
std::vector<FEntity> FindEntitiesInBox(const FScene& Scene,
									   const FRenderer& Renderer,
									   const FRenderView& View,
									   const glm::vec2& ImageSize,
									   const glm::vec2& Min,
									   const glm::vec2& Max);

/**
 * Where something goes in the world that is moved along with the one that the gizmo's handles are at. PivotStart and
 * PivotNow are that one's matrix when the drag began and now, and Start is where the other was when it began. It moves
 * the same way, turns around the pivot, or grows as much as the pivot does, away from it. If the pivot has no size to
 * tell a rotation or a scale from, the other stays.
 */
glm::mat4
FollowGizmo(EGizmoOperation Operation, const glm::mat4& PivotStart, const glm::mat4& PivotNow, const glm::mat4& Start);
