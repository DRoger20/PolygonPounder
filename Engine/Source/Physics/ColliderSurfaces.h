#pragma once

#include "Core/MeshData.h"
#include "Core/PhysicsTypes.h"

/**
 * Finds the surfaces of colliders, exactly as physics has them, without a physics world: for navigation. Meshes finds
 * what ConvexHull and Mesh colliders are made from (FPhysicsWorldDesc::Meshes). The ground of landscapes is not among
 * them: it has far more triangles than anybody asks for at once, and who needs it reads the landscape.
 */
FColliderSurfaceSource MakeColliderSurfaceSource(FMeshGeometrySource Meshes);
