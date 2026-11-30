#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/Renderer.h"

#include <glm/glm.hpp>

enum class EGizmoOperation : uint8
{
	Translate,
	Rotate,
	Scale,
};

/** The axes the handles follow. Scaling always uses the object's own axes. */
enum class EGizmoSpace : uint8
{
	World,
	Local,
};

/**
 * Translate, rotate and scale handles for one world transform (ImGuizmo underneath), drawn over the part of the
 * current ImGui window that shows a view. Each frame: BeginFrame once, then Manipulate inside the window for the
 * object being edited (or not at all). Dragging needs the mouse not to be over another ImGui item.
 */
class FTransformGizmo
{
public:
	EGizmoOperation Operation = EGizmoOperation::Translate;
	EGizmoSpace Space = EGizmoSpace::World;

	/** Steps used while snapping: metres, degrees and scale factor. */
	float TranslateSnap = 0.5f;
	float RotateSnapDegrees = 15.0f;
	float ScaleSnap = 0.1f;

	/** Starts a UI frame for the gizmo; call it once per frame, after ImGui::NewFrame. */
	void BeginFrame();

	/**
	 * Draws the handles for World as View sees it, shown in the screen rectangle at RectMin of RectSize pixels, and
	 * lets the user drag them. Returns true when World was changed this frame (it then holds the new transform).
	 * bSnap rounds the change to the snap steps.
	 */
	bool Manipulate(
		const FRenderView& View, const glm::vec2& RectMin, const glm::vec2& RectSize, glm::mat4& World, bool bSnap);

	/** True when the mouse is over a handle drawn this frame, or a handle is being dragged. */
	bool IsHovered() const { return bHovered; }

	/** True while a handle is being dragged. */
	bool IsUsing() const;

private:
	bool bHovered = false;
};
