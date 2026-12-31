#include "Core/Frustum.h"

#include <algorithm>

FFrustum::FFrustum(const glm::mat4& ViewProjection)
{
	const glm::mat4 Rows = glm::transpose(ViewProjection);
	Planes = {Rows[3] + Rows[0], Rows[3] - Rows[0], Rows[3] + Rows[1], Rows[3] - Rows[1], Rows[2], Rows[3] - Rows[2]};
}

bool FFrustum::Intersects(const FBounds& Bounds, const glm::mat4& World) const
{
	const glm::vec4 Center = World * glm::vec4(Bounds.GetCenter(), 1.0f);
	const glm::vec3 HalfExtent = Bounds.GetExtent() * 0.5f;
	const glm::vec4 AxisX = World[0] * HalfExtent.x;
	const glm::vec4 AxisY = World[1] * HalfExtent.y;
	const glm::vec4 AxisZ = World[2] * HalfExtent.z;
	for (const glm::vec4& Plane : Planes)
	{
		// How far inside the plane the corner is that is farthest inside.
		const float Farthest = glm::dot(Plane, Center) + glm::abs(glm::dot(Plane, AxisX)) +
							   glm::abs(glm::dot(Plane, AxisY)) + glm::abs(glm::dot(Plane, AxisZ));
		// Not true for a NaN, so that what has one is kept.
		if (Farthest < 0.0f)
		{
			return false;
		}
	}
	return true;
}

bool FFrustum::Intersects(std::span<const glm::vec3> Points) const
{
	return std::none_of(Planes.begin(),
						Planes.end(),
						[Points](const glm::vec4& Plane)
						{
							return std::all_of(Points.begin(),
											   Points.end(),
											   [&Plane](const glm::vec3& Point)
											   { return glm::dot(Plane, glm::vec4(Point, 1.0f)) < 0.0f; });
						});
}
