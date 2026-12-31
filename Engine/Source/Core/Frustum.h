#pragma once

#include "Core/MeshData.h"

#include <glm/glm.hpp>

#include <array>
#include <span>

/** The part of the world that a camera or a light sees, between its six planes: for leaving out what is not in there.
 */
class FFrustum
{
public:
	/** From the matrix that takes the world to clip space, with depths from 0 to w (glm's _ZO projections). */
	explicit FFrustum(const glm::mat4& ViewProjection);

	/**
	 * False only if the box, moved by World, is not in the frustum for certain. A large box near one of its edges can
	 * be outside and still give true, and so do boxes whose matrix has no usable numbers.
	 */
	bool Intersects(const FBounds& Bounds, const glm::mat4& World) const;

	/** The same for the smallest shape without dents that holds all points: false only if it is not in for certain. */
	bool Intersects(std::span<const glm::vec3> Points) const;

private:
	/** Points inside have a dot product of at least 0 with each. Not normalised. */
	std::array<glm::vec4, 6> Planes;
};
