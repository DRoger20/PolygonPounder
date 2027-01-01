#include "Core/MeshSimplifier.h"

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
/** A square of ground of Cells x Cells squares, 1 m each, as high as Height says. */
template <typename THeight>
FMeshData MakeGround(uint32 Cells, THeight&& Height)
{
	FMeshData Mesh;
	for (uint32 Z = 0; Z <= Cells; ++Z)
	{
		for (uint32 X = 0; X <= Cells; ++X)
		{
			FVertex Vertex;
			Vertex.Position = glm::vec3(static_cast<float>(X), Height(static_cast<float>(X)), static_cast<float>(Z));
			Vertex.UV = glm::vec2(Vertex.Position.x, Vertex.Position.z) / static_cast<float>(Cells);
			Mesh.Vertices.push_back(Vertex);
		}
	}
	for (uint32 Z = 0; Z < Cells; ++Z)
	{
		for (uint32 X = 0; X < Cells; ++X)
		{
			const uint32 Corner = Z * (Cells + 1) + X;
			const uint32 Below = Corner + Cells + 1;
			Mesh.Indices.insert(Mesh.Indices.end(), {Corner, Below, Corner + 1, Corner + 1, Below, Below + 1});
		}
	}
	return Mesh;
}

/** How far the level's corners and edges are from a ball around the origin, at most: all of it is inside of the ball.
 */
float GetDistanceFromBall(const FMeshData& Mesh, const std::vector<uint32>& Indices, float Radius)
{
	float Farthest = 0.0f;
	for (size_t First = 0; First < Indices.size(); First += 3)
	{
		const glm::vec3 Middle = (Mesh.Vertices[Indices[First]].Position + Mesh.Vertices[Indices[First + 1]].Position +
								  Mesh.Vertices[Indices[First + 2]].Position) /
								 3.0f;
		Farthest = std::max(Farthest, Radius - glm::length(Middle));
	}
	return Farthest;
}
} // namespace

TEST_CASE("A mesh of many triangles gets simpler and simpler versions of the same shape")
{
	FMeshData Ball = FMeshPrimitives::CreateSphere(1.0f, 128, 64);
	const FMeshData Before = Ball;
	AddSimplerLevels(Ball);
	CHECK(Ball.IsValid());
	CHECK(Ball.Indices == Before.Indices);
	CHECK(Ball.Vertices.size() == Before.Vertices.size());
	REQUIRE(Ball.Levels.size() >= 4);

	size_t Last = Ball.Indices.size();
	float LastError = 0.0f;
	for (const FMeshLevel& Level : Ball.Levels)
	{
		CAPTURE(Level.Indices.size());
		CHECK(Level.Indices.size() < Last);
		CHECK(Level.Error > LastError);
		Last = Level.Indices.size();
		LastError = Level.Error;
		// What it says of itself is true, or nearly: the error is measured at the corners.
		CHECK(GetDistanceFromBall(Ball, Level.Indices, 1.0f) < 1.5f * Level.Error + 0.01f);
	}
	// The first has about half of the triangles, and looks the same from a few metres away.
	CHECK(Ball.Levels[0].Indices.size() < Ball.Indices.size() * 6 / 10);
	CHECK(Ball.Levels[0].Error < 0.02f);
	CHECK(Ball.Levels.back().Indices.size() < Ball.Indices.size() / 12);
}

TEST_CASE("Flat ground needs few triangles, and a step in it stays")
{
	FMeshData Flat = MakeGround(32, [](float) { return 0.0f; });
	AddSimplerLevels(Flat);
	REQUIRE(!Flat.Levels.empty());
	CHECK(Flat.Levels[0].Error < 1e-3f);

	FMeshData Step = MakeGround(32, [](float X) { return X < 16.0f ? 0.0f : 4.0f; });
	AddSimplerLevels(Step);
	REQUIRE(!Step.Levels.empty());
	for (const FMeshLevel& Level : Step.Levels)
	{
		if (Level.Error > 0.5f)
		{
			continue;
		}
		// Both heights are there, as wide as they were.
		float LowTo = -1.0f;
		float HighFrom = 100.0f;
		for (const uint32 Index : Level.Indices)
		{
			const glm::vec3& Place = Step.Vertices[Index].Position;
			LowTo = Place.y < 2.0f ? std::max(LowTo, Place.x) : LowTo;
			HighFrom = Place.y > 2.0f ? std::min(HighFrom, Place.x) : HighFrom;
		}
		CHECK(LowTo == doctest::Approx(15.0f).epsilon(0.1));
		CHECK(HighFrom == doctest::Approx(16.0f).epsilon(0.1));
	}
}

TEST_CASE("Small, broken and skinned meshes")
{
	FMeshData Box = FMeshPrimitives::CreateBox(glm::vec3(1.0f));
	AddSimplerLevels(Box);
	CHECK(Box.Levels.empty());

	FMeshData Nothing;
	AddSimplerLevels(Nothing);
	CHECK(Nothing.Levels.empty());

	FMeshData Broken = FMeshPrimitives::CreateSphere(1.0f);
	Broken.Indices.back() = 1000000;
	AddSimplerLevels(Broken);
	CHECK(Broken.Levels.empty());

	// Levels of a mesh that is not the same any more are made again.
	FMeshData Ball = FMeshPrimitives::CreateSphere(1.0f);
	AddSimplerLevels(Ball);
	REQUIRE(!Ball.Levels.empty());
	const size_t NumLevels = Ball.Levels.size();
	AddSimplerLevels(Ball);
	CHECK(Ball.Levels.size() == NumLevels);
	Ball.ComputeTangents();
	CHECK(Ball.Levels.empty());

	// The levels of a skinned mesh use its vertices, and with them their bones.
	FMeshData Skinned = FMeshPrimitives::CreateSphere(1.0f);
	Skinned.SkinBones.push_back({"Root", glm::mat4(1.0f)});
	Skinned.SkinWeights.resize(Skinned.Vertices.size());
	AddSimplerLevels(Skinned);
	CHECK(!Skinned.Levels.empty());
	CHECK(Skinned.IsValid());

	// Triangles without an area, at one place, are no reason to fail.
	FMeshData Point = FMeshPrimitives::CreateSphere(1.0f);
	for (FVertex& Vertex : Point.Vertices)
	{
		Vertex.Position = glm::vec3(0.0f);
	}
	AddSimplerLevels(Point);
	CHECK(Point.IsValid());

	// A level with an index that is out of range is as bad as the mesh itself.
	FMeshData Wrong = FMeshPrimitives::CreateSphere(1.0f);
	Wrong.Levels.push_back({{0, 1, 1000000}, 0.1f});
	CHECK_FALSE(Wrong.IsValid());
	Wrong.Levels[0].Indices = {};
	CHECK_FALSE(Wrong.IsValid());
}
