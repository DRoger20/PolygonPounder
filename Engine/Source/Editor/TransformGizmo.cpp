#include "Editor/TransformGizmo.h"

#include <imgui.h>

#include <ImGuizmo.h>

#include <glm/gtc/type_ptr.hpp>

namespace
{
ImGuizmo::OPERATION ToImGuizmo(EGizmoOperation Operation)
{
	switch (Operation)
	{
		case EGizmoOperation::Rotate:
			return ImGuizmo::ROTATE;
		case EGizmoOperation::Scale:
			return ImGuizmo::SCALE;
		case EGizmoOperation::Translate:
			break;
	}
	return ImGuizmo::TRANSLATE;
}
} // namespace

void FTransformGizmo::BeginFrame()
{
	ImGuizmo::BeginFrame();
	bHovered = false;
}

bool FTransformGizmo::Manipulate(
	const FRenderView& View, const glm::vec2& RectMin, const glm::vec2& RectSize, glm::mat4& World, bool bSnap)
{
	if (RectSize.x <= 0.0f || RectSize.y <= 0.0f)
	{
		return false;
	}
	ImGuizmo::SetOrthographic(false);
	ImGuizmo::SetDrawlist();
	ImGuizmo::SetRect(RectMin.x, RectMin.y, RectSize.x, RectSize.y);
	// The engine's clip space is the one ImGuizmo expects: y up, depth from 0 to 1.
	const glm::mat4 ViewMatrix = glm::inverse(View.CameraToWorld);
	const glm::mat4 Projection = View.Camera.GetProjectionMatrix(RectSize.x / RectSize.y);
	glm::vec3 Snap(TranslateSnap);
	if (Operation == EGizmoOperation::Rotate)
	{
		Snap = glm::vec3(RotateSnapDegrees);
	}
	else if (Operation == EGizmoOperation::Scale)
	{
		Snap = glm::vec3(ScaleSnap);
	}
	const bool bChanged = ImGuizmo::Manipulate(glm::value_ptr(ViewMatrix),
											   glm::value_ptr(Projection),
											   ToImGuizmo(Operation),
											   Space == EGizmoSpace::Local ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
											   glm::value_ptr(World),
											   nullptr,
											   bSnap ? glm::value_ptr(Snap) : nullptr);
	bHovered = ImGuizmo::GetHoveredMoveType() != ImGuizmo::MT_NONE || ImGuizmo::IsUsing();
	return bChanged;
}

bool FTransformGizmo::IsUsing() const
{
	return ImGuizmo::IsUsing();
}
