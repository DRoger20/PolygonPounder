#pragma once

#include "Core/MeshData.h"
#include "Core/PhysicsTypes.h"

/**
 * Finds the surfaces of colliders, exactly as physics has them, without a physics world: for navigation. Meshes finds
 * what ConvexHull and Mesh colliders are made from (FPhysicsWorldDesc::Meshes).
 */
FColliderSurfaceSource MakeColliderSurfaceSource(FMeshGeometrySource Meshes);
