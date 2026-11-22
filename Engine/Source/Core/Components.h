#pragma once

#include "Core/Entity.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

/** Human readable entity name, used by the editor and by scripting lookups. */
struct FNameComponent
{
	std::string Name;
};

/** Local space transform relative to the parent entity (or the world if there is none). */
struct FTransformComponent
{
	glm::vec3 Position{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};

	glm::mat4 GetLocalMatrix() const;
};

/** Parent/child links. Managed exclusively through FScene to keep both directions consistent. */
struct FHierarchyComponent
{
	FEntity Parent = NullEntity;
	std::vector<FEntity> Children;
};
