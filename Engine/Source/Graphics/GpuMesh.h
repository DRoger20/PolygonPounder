#pragma once

#include "Core/MeshData.h"

#include <nvrhi/nvrhi.h>

#include <vector>

/** A mesh itself, or a simpler version of it (FMeshLevel). */
struct FGpuMeshLevel
{
	/** Its part of the index buffer. */
	uint32 FirstIndex = 0;
	uint32 NumIndices = 0;
	/** How far it is from the mesh itself, in the mesh's space. */
	float Error = 0.0f;
	/** The same indices, for finding what it hides; none for the mesh itself, and if it has too many for that. */
	std::vector<uint32> Indices;
};

/** What the passes of FRenderer draw: vertices (FVertex) and triangles on the GPU, and what the CPU has to know. */
struct FGpuMesh
{
	nvrhi::BufferHandle VertexBuffer;
	nvrhi::BufferHandle IndexBuffer;
	/** The mesh itself first, then simpler and simpler ones. */
	std::vector<FGpuMeshLevel> Levels;
	FBounds Bounds;
	FMeshGeometry Geometry;
	/** Geometry is not the mesh itself, but a simple shape that no level of it leaves uncovered: it hides no more. */
	bool bGeometryIsInside = false;

	/** The triangles of Geometry that hide what is behind a level. None if it has too many to find that out. */
	const std::vector<uint32>& GetOccluder(uint32 Level) const
	{
		return Level == 0 || bGeometryIsInside ? Geometry.Indices : Levels[Level].Indices;
	}
};
