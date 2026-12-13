#pragma once

// Private to the physics module, because it includes Jolt.

#include <Jolt/Jolt.h>

#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

inline JPH::Vec3 ToJolt(const glm::vec3& V)
{
	return JPH::Vec3(V.x, V.y, V.z);
}

inline JPH::Quat ToJolt(const glm::quat& Q)
{
	return JPH::Quat(Q.x, Q.y, Q.z, Q.w);
}

inline glm::vec3 ToGlm(JPH::Vec3Arg V)
{
	return glm::vec3(V.GetX(), V.GetY(), V.GetZ());
}

inline glm::quat ToGlm(JPH::QuatArg Q)
{
	return glm::quat(Q.GetW(), Q.GetX(), Q.GetY(), Q.GetZ());
}
