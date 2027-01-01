#pragma once

// Private to the physics module, because it includes Jolt.

#include "Core/Components.h"
#include "Core/LandscapeLibrary.h"
#include "Core/MeshData.h"
#include "Core/Registry.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

/** Jolt has globals that all who use it in the process share. They are there for as long as somebody has one of these.
 */
class FJoltLease
{
public:
	FJoltLease();
	~FJoltLease();

	FJoltLease(const FJoltLease&) = delete;
	FJoltLease& operator=(const FJoltLease&) = delete;
};

/**
 * Takes an entity's matrix apart. A matrix does not say which axes were mirrored, so the signs of the scale are those
 * of EntityScale, the entity's own: the rotation is then the one it was given, not one that stands in for a mirroring.
 * Where a mirrored parent leaves a mirroring unaccounted for, it goes to X.
 */
void DecomposeMatrix(const glm::mat4& M,
					 const glm::vec3& EntityScale,
					 glm::vec3& OutPosition,
					 glm::quat& OutRotation,
					 glm::vec3& OutScale);

/** An entity's collider with what it is made from. */
struct FColliderSettings : FColliderComponent
{
	/** Null for all but the ground of a landscape (GetColliderLandscape). */
	std::shared_ptr<const FLandscape> Landscape;
};

/** Makes the shapes of colliders. A FJoltLease has to outlive it. */
class FColliderShapes
{
public:
	/**
	 * Meshes finds what ConvexHull and Mesh colliders are made from, and Landscapes the ground; without them, there are
	 * none.
	 */
	FColliderShapes(FMeshGeometrySource InMeshes, FLandscapeSource InLandscapes)
		: Meshes(std::move(InMeshes)), Landscapes(std::move(InLandscapes))
	{
	}

	/**
	 * An entity's collider with the mesh it is made from, its own or its MeshRenderer's, and none for shapes that need
	 * none.
	 */
	FColliderSettings Read(const FRegistry& Registry, FEntity Entity) const;

	/** The shape of a collider at a scale, or nullptr with the reason in OutError. */
	JPH::ShapeRefC Create(const FColliderSettings& Collider, const glm::vec3& Scale, std::string& OutError);

private:
	/** The ground of a landscape, or nullptr with the reason in OutError. */
	JPH::ShapeRefC GetLandscapeShape(const std::shared_ptr<const FLandscape>& Landscape,
									 const glm::vec3& Scale,
									 std::string& OutError);
	/** The shape of a mesh, mirrored where Scale is negative but not scaled, or nullptr with the reason in OutError. */
	JPH::ShapeRefC GetMeshShape(EColliderShape Kind, uint32 MeshId, const glm::vec3& Scale, std::string& OutError);

	FMeshGeometrySource Meshes;
	FLandscapeSource Landscapes;
	/**
	 * Shapes made from meshes, at their own scale, shared by all that use them: by kind, mesh id and the axes they are
	 * mirrored on (a bit for each).
	 */
	std::map<std::tuple<EColliderShape, uint32, uint32>, JPH::ShapeRefC> MeshShapes;
	/** The shapes of landscapes that bodies have, and the last that one had. */
	std::map<std::shared_ptr<const FLandscape>, JPH::ShapeRefC> LandscapeShapes;
};
