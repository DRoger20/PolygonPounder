#include "Core/MeshSimplifier.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
/** The most levels below the mesh itself: the last one has about a hundredth of its triangles. */
constexpr size_t MaxLevels = 7;
/** A level that is not at least this much simpler than the last is not worth its memory. */
constexpr float MostTrianglesOfLast = 0.8f;
/** Nothing is simplified further than to this, in parts of the mesh's size: it would be another shape. */
constexpr float MaxError = 0.25f;

/**
 * How far the light on a surface may be off, in parts of the mesh's size, for a normal that is off by its own length,
 * and the same for texture coordinates that are off by 1.
 */
constexpr float NormalWeight = 0.3f;
constexpr float TextureWeight = 0.2f;
} // namespace

void AddSimplerLevels(FMeshData& Mesh)
{
	Mesh.Levels.clear();
	if (!Mesh.IsValid() || Mesh.GetNumTriangles() < MinTrianglesToSimplify)
	{
		return;
	}

	static_assert(offsetof(FVertex, UV) == offsetof(FVertex, Normal) + sizeof(glm::vec3),
				  "the normal and the texture coordinates are read as one list of numbers");
	constexpr float Weights[] = {NormalWeight, NormalWeight, NormalWeight, TextureWeight, TextureWeight};
	const float* const Positions = &Mesh.Vertices.front().Position.x;
	const float* const Attributes = &Mesh.Vertices.front().Normal.x;
	const size_t NumVertices = Mesh.Vertices.size();
	const float Size = meshopt_simplifyScale(Positions, NumVertices, sizeof(FVertex));

	const std::vector<uint32>* Last = &Mesh.Indices;
	float LastError = 0.0f;
	while (Mesh.Levels.size() < MaxLevels && Last->size() / 3 >= MinTrianglesToSimplify / 2)
	{
		const size_t Target = Last->size() / 6 * 3;
		FMeshLevel Level;
		Level.Indices.resize(Last->size());
		float Error = 0.0f;
		const size_t NumIndices = meshopt_simplifyWithAttributes(
			Level.Indices.data(),
			Last->data(),
			Last->size(),
			Positions,
			NumVertices,
			sizeof(FVertex),
			Attributes,
			sizeof(FVertex),
			Weights,
			std::size(Weights),
			nullptr,
			Target,
			MaxError * Size,
			meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPrune,
			&Error);
		if (NumIndices == 0 || static_cast<float>(NumIndices) > MostTrianglesOfLast * static_cast<float>(Last->size()))
		{
			break;
		}
		Level.Indices.resize(NumIndices);
		meshopt_optimizeVertexCache(Level.Indices.data(), Level.Indices.data(), NumIndices, NumVertices);
		// Each level is made from the one before, so what that one is off adds to its own.
		LastError += Error;
		Level.Error = LastError;
		Mesh.Levels.push_back(std::move(Level));
		Last = &Mesh.Levels.back().Indices;
	}
}
