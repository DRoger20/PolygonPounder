#pragma once

#include "Core/MeshData.h"

/** Meshes with fewer triangles than this are drawn as they are, however far away. */
inline constexpr uint32 MinTrianglesToSimplify = 256;

/**
 * Makes simpler versions of a mesh, for when it is so far away that nobody sees the difference, and puts them into its
 * Levels: each has about half of the triangles of the one before. What matters for the shape and for the light on it is
 * kept the longest, edges between smooth groups and the seams of textures among it. Stops where nothing more can be
 * taken away without changing what the mesh is, so a mesh can have no levels at all, as one of few triangles has. They
 * all use the mesh's own vertices, and with them its bones.
 *
 * A mesh of a million triangles takes about a second. Does nothing unless the mesh IsValid. Call it last: whatever
 * changes the vertices or the indices makes the levels wrong.
 */
void AddSimplerLevels(FMeshData& Mesh);
