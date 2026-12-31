#include "Editor/SelectionTools.h"

#include "Core/Components.h"
#include "Core/Log.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_set>

namespace
{
/** The box around the meshes of an entity and of all below it, or around its own place if there are none. */
FBounds GetBoundsOrPlace(const FScene& Scene, const FRenderer* Renderer, FEntity Entity)
{
	if (Renderer != nullptr)
	{
		if (const std::optional<FBounds> Bounds = Renderer->GetWorldBounds(Scene, Scene.GetSubtrees({&Entity, 1})))
		{
			return *Bounds;
		}
	}
	const glm::vec3 Place(Scene.GetWorldMatrix(Entity)[3]);
	return {Place, Place};
}

/** The axes of a matrix, each of length 1, and how long they were; nothing if they do not span the space. */
struct FAxes
{
	glm::mat3 Directions{1.0f};
	glm::vec3 Lengths{1.0f};
};

std::optional<FAxes> GetAxes(const glm::mat4& Matrix)
{
	FAxes Axes;
	for (glm::length_t Index = 0; Index < 3; ++Index)
	{
		const glm::vec3 Axis(Matrix[Index]);
		Axes.Lengths[Index] = glm::length(Axis);
		Axes.Directions[Index] = Axis / Axes.Lengths[Index];
	}
	// Written so that NaN, from an axis without a length, fails.
	if (!(std::abs(glm::determinant(Axes.Directions)) > 1e-6f))
	{
		return std::nullopt;
	}
	return Axes;
}
} // namespace

bool HasPlaceInWorld(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const FWidgetComponent* Widget =
		Registry.IsValid(Entity) ? Registry.FindComponent<FWidgetComponent>(Entity) : nullptr;
	return Registry.IsValid(Entity) && (Widget == nullptr || Widget->Space == EWidgetSpace::World);
}

FEntity GroupSelection(FEditorSession& Session, const FRenderer* Renderer)
{
	const std::vector<FEntity> Roots = Session.GetSelectedRoots();
	if (Roots.empty())
	{
		return NullEntity;
	}
	FBounds All{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(std::numeric_limits<float>::lowest())};
	for (FEntity Root : Roots)
	{
		const FBounds Bounds = GetBoundsOrPlace(Session.GetScene(), Renderer, Root);
		All.Min = glm::min(All.Min, Bounds.Min);
		All.Max = glm::max(All.Max, Bounds.Max);
	}
	const glm::vec3 Center = All.GetCenter();
	return Session.GroupEntities(Roots, glm::vec3(Center.x, All.Min.y, Center.z));
}

size_t SnapSelectionToFloor(FEditorSession& Session, const FRenderer& Renderer)
{
	struct FFalling
	{
		FEntity Entity;
		FBounds Bounds;
	};
	const FScene& Scene = Session.GetScene();
	std::vector<FFalling> Falling;
	for (FEntity Root : Session.GetSelectedRoots())
	{
		if (HasPlaceInWorld(Scene, Root))
		{
			Falling.push_back({Root, GetBoundsOrPlace(Scene, &Renderer, Root)});
		}
	}
	std::stable_sort(Falling.begin(),
					 Falling.end(),
					 [](const FFalling& A, const FFalling& B) { return A.Bounds.Min.y < B.Bounds.Min.y; });

	size_t NumFound = 0;
	Session.BeginEditGroup("Snap to Floor");
	for (const FFalling& Each : Falling)
	{
		// From its middle, so that what is sunk into the floor comes up.
		const std::vector<FEntity> Own = Scene.GetSubtrees({&Each.Entity, 1});
		const std::optional<FSurfaceHit> Floor = Renderer.Raycast(
			Scene, Each.Bounds.GetCenter(), glm::vec3(0.0f, -1.0f, 0.0f), std::numeric_limits<float>::max(), Own);
		if (!Floor)
		{
			continue;
		}
		++NumFound;
		const glm::vec3 Way(0.0f, Floor->Position.y - Each.Bounds.Min.y, 0.0f);
		if (Way.y != 0.0f)
		{
			Session.SetWorldMatrix(Each.Entity,
								   glm::translate(glm::mat4(1.0f), Way) * Scene.GetWorldMatrix(Each.Entity));
		}
	}
	Session.EndEditGroup();
	if (NumFound == 0 && !Falling.empty())
	{
		PP_LOG(Editor, Warning, "There is no mesh below the selection to put it on");
	}
	return NumFound;
}

std::vector<FEntity> FindEntitiesInBox(const FScene& Scene,
									   const FRenderer& Renderer,
									   const FRenderView& View,
									   const glm::vec2& ImageSize,
									   const glm::vec2& Min,
									   const glm::vec2& Max)
{
	const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(ImageSize.x / ImageSize.y);
	const auto IsInBox = [&](const glm::vec3& Point)
	{
		const glm::vec4 Clip = ViewProjection * glm::vec4(Point, 1.0f);
		const glm::vec2 Pixel = glm::vec2(0.5f + 0.5f * Clip.x / Clip.w, 0.5f - 0.5f * Clip.y / Clip.w) * ImageSize;
		// In front of the camera, and written so that NaN fails.
		return Clip.z > 0.0f && Pixel.x >= Min.x && Pixel.x <= Max.x && Pixel.y >= Min.y && Pixel.y <= Max.y;
	};
	std::vector<FEntity> Found;
	std::unordered_set<FEntity> Taken;
	Scene.GetRegistry().ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent&)
		{
			const std::optional<FBounds> Bounds = Renderer.GetWorldBounds(Scene, {&Entity, 1});
			if (Bounds && IsInBox(Bounds->GetCenter()) && Taken.insert(Entity).second)
			{
				Found.push_back(Entity);
			}
		});
	for (const FViewIcon& Icon : View.Icons)
	{
		if (IsInBox(Icon.Position) && Taken.insert(Icon.Entity).second)
		{
			Found.push_back(Icon.Entity);
		}
	}
	return Found;
}

glm::mat4
FollowGizmo(EGizmoOperation Operation, const glm::mat4& PivotStart, const glm::mat4& PivotNow, const glm::mat4& Start)
{
	const glm::vec3 Pivot(PivotStart[3]);
	const glm::vec3 Away = glm::vec3(Start[3]) - Pivot;
	glm::mat4 Moved = Start;
	if (Operation == EGizmoOperation::Translate)
	{
		Moved[3] += PivotNow[3] - PivotStart[3];
		return Moved;
	}
	const std::optional<FAxes> From = GetAxes(PivotStart);
	const std::optional<FAxes> To = GetAxes(PivotNow);
	if (!From || !To)
	{
		return Start;
	}
	if (Operation == EGizmoOperation::Rotate)
	{
		const glm::mat3 Rotation = To->Directions * glm::inverse(From->Directions);
		Moved = glm::mat4(Rotation * glm::mat3(Start));
		Moved[3] = glm::vec4(Pivot + Rotation * Away, 1.0f);
		return Moved;
	}
	// Along its own axes, since a scale along others would bend it.
	const glm::vec3 Factors = To->Lengths / From->Lengths;
	for (glm::length_t Index = 0; Index < 3; ++Index)
	{
		Moved[Index] *= Factors[Index];
	}
	Moved[3] = glm::vec4(Pivot + From->Directions * (Factors * (glm::inverse(From->Directions) * Away)), 1.0f);
	return Moved;
}
