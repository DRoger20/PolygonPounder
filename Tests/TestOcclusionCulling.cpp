#include "Core/Components.h"
#include "Core/OcclusionCulling.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <random>
#include <vector>

namespace
{
/** A box of 1 m. */
constexpr FBounds Box{glm::vec3(-0.5f), glm::vec3(0.5f)};

FMeshGeometry MakeGeometry(const FMeshData& Mesh)
{
	FMeshGeometry Geometry;
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		Geometry.Positions.push_back(Vertex.Position);
	}
	Geometry.Indices = Mesh.Indices;
	return Geometry;
}

glm::mat4 Place(const glm::vec3& Position, const glm::vec3& Scale = glm::vec3(1.0f))
{
	return glm::scale(glm::translate(glm::mat4(1.0f), Position), Scale);
}

/** A camera at the origin that looks down -Z, 90 degrees high, with a picture of 320 x 180. */
struct FOcclusionFixture
{
	FMeshGeometry BoxGeometry = MakeGeometry(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
	FCameraView View;
	FOcclusionBuffer Buffer;

	FOcclusionFixture()
	{
		View.Camera.FovYDegrees = 90.0f;
		Begin();
	}

	void Begin(uint32 Width = 320, uint32 Height = 180)
	{
		Buffer.Begin(
			View.GetViewProjectionMatrix(static_cast<float>(Width) / static_cast<float>(Height)), Width, Height);
	}

	void AddBox(const glm::mat4& World)
	{
		Buffer.AddOccluder(BoxGeometry.Positions, BoxGeometry.Indices, World, false);
	}

	bool IsHidden(const glm::vec3& Position, const glm::vec3& Scale = glm::vec3(1.0f)) const
	{
		return Buffer.IsHidden(Box, Place(Position, Scale));
	}
};
} // namespace

TEST_CASE("What is behind a wall is hidden, and nothing else")
{
	FOcclusionFixture Fixture;
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));

	// 8 m wide and high at 10 m, where the picture is 20 m high and 35.6 m wide.
	Fixture.AddBox(Place(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(8.0f, 8.0f, 0.2f)));
	CHECK(Fixture.Buffer.GetNumTriangles() == 2);
	CHECK(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
	CHECK(Fixture.IsHidden(glm::vec3(6.0f, 6.0f, -20.0f)));
	CHECK(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -11.0f)));
	// In front of it, as far away as it, or through it.
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -5.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -10.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f), glm::vec3(1.0f, 1.0f, 30.0f)));
	// The wall itself.
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(8.0f, 8.0f, 0.2f)));
	// Beside it, and partly beside it.
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(12.0f, 0.0f, -20.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(8.0f, 0.0f, -20.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f), glm::vec3(40.0f, 1.0f, 1.0f)));
	// A box around the camera or behind it, and one outside of the picture.
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f), glm::vec3(100.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, 20.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(200.0f, 0.0f, -20.0f)));
	// What is only partly in the picture counts with that part.
	Fixture.AddBox(Place(glm::vec3(17.0f, 0.0f, -10.0f), glm::vec3(10.0f, 8.0f, 0.2f)));
	CHECK(Fixture.IsHidden(glm::vec3(35.0f, 0.0f, -20.0f), glm::vec3(4.0f, 1.0f, 1.0f)));

	Fixture.Buffer.Clear();
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
	// Without a picture there is nothing to draw on.
	Fixture.AddBox(Place(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(8.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
	Fixture.Begin();
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
}

TEST_CASE("Walls of several parts hide as one, and a gap between them does not")
{
	FOcclusionFixture Fixture;
	// The corners of the parts are at no even numbers of samples.
	const auto AddWall = [&Fixture](float Gap)
	{
		for (int32 X = -4; X <= 4; ++X)
		{
			for (int32 Y = -4; Y <= 4; ++Y)
			{
				Fixture.AddBox(Place(glm::vec3(1.37f * static_cast<float>(X) + (X > 0 ? Gap : 0.0f),
											   1.37f * static_cast<float>(Y),
											   -10.0f),
									 glm::vec3(1.37f, 1.37f, 0.5f)));
			}
		}
	};
	AddWall(0.0f);
	CHECK(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f), glm::vec3(16.0f, 16.0f, 1.0f)));

	Fixture.Begin();
	AddWall(0.5f);
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f), glm::vec3(16.0f, 16.0f, 1.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(1.87f, 0.0f, -20.0f)));
	CHECK(Fixture.IsHidden(glm::vec3(-4.0f, 0.0f, -20.0f)));

	// Something farther behind the gap closes it, for what is behind both.
	Fixture.AddBox(Place(glm::vec3(1.87f, 0.0f, -15.0f), glm::vec3(3.0f, 20.0f, 0.5f)));
	CHECK(Fixture.IsHidden(glm::vec3(1.87f, 0.0f, -20.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(1.0f, 0.0f, -12.0f)));
}

TEST_CASE("Surfaces hide from the side that is drawn")
{
	FOcclusionFixture Fixture;
	const FMeshGeometry Plane = MakeGeometry(FMeshPrimitives::CreatePlane(1.0f, 1.0f));
	// It faces up, and then the camera.
	const glm::mat4 Facing =
		glm::rotate(Place(glm::vec3(0.0f, 0.0f, -10.0f)), glm::radians(90.0f), glm::vec3(1, 0, 0)) *
		glm::scale(glm::mat4(1.0f), glm::vec3(8.0f));
	const glm::mat4 Away = glm::rotate(Place(glm::vec3(0.0f, 0.0f, -10.0f)), glm::radians(-90.0f), glm::vec3(1, 0, 0)) *
						   glm::scale(glm::mat4(1.0f), glm::vec3(8.0f));
	const glm::mat4 Mirrored = Facing * glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
	const auto Hides = [&](const glm::mat4& World, bool bBothSides)
	{
		Fixture.Begin();
		Fixture.Buffer.AddOccluder(Plane.Positions, Plane.Indices, World, bBothSides);
		return Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f));
	};
	CHECK(Hides(Facing, false));
	CHECK_FALSE(Hides(Away, false));
	CHECK(Hides(Away, true));
	CHECK(Hides(Mirrored, false));
	CHECK_FALSE(Hides(Away * glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f)), false));
	// From inside of a box one sees out.
	Fixture.Begin();
	Fixture.AddBox(Place(glm::vec3(0.0f), glm::vec3(8.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
}

TEST_CASE("A wall that goes past the camera hides what is behind it")
{
	FOcclusionFixture Fixture;
	// 1 m to the right of the camera, from 50 m behind it to 50 m in front of it. It takes the right half of the
	// picture but for a strip in the middle.
	Fixture.AddBox(Place(glm::vec3(1.5f, 0.0f, 0.0f), glm::vec3(1.0f, 60.0f, 100.0f)));
	CHECK(Fixture.Buffer.GetNumTriangles() > 0);
	CHECK(Fixture.IsHidden(glm::vec3(20.0f, 0.0f, -20.0f)));
	CHECK(Fixture.IsHidden(glm::vec3(10.0f, 5.0f, -6.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(-10.0f, 0.0f, -20.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.5f, 0.0f, -6.0f), glm::vec3(0.5f)));
	// Beyond its end.
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -80.0f)));

	// Ground from the camera to the horizon hides what is below it, and nothing above it.
	Fixture.Begin();
	Fixture.AddBox(Place(glm::vec3(0.0f, -2.5f, 0.0f), glm::vec3(1000.0f, 1.0f, 1000.0f)));
	CHECK(Fixture.IsHidden(glm::vec3(0.0f, -20.0f, -30.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, -1.5f, -30.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 20.0f, -30.0f)));
}

TEST_CASE("Nothing that a ray can reach is hidden, in scenes of boxes at random")
{
	std::mt19937 Random(7);
	const auto Number = [&Random](float From, float To)
	{ return From + (To - From) * static_cast<float>(Random() % 10000u) / 9999.0f; };
	FOcclusionFixture Fixture;
	uint32 NumHidden = 0;
	for (uint32 Round = 0; Round < 40; ++Round)
	{
		std::vector<glm::mat4> Occluders;
		for (uint32 Index = 0; Index < 12; ++Index)
		{
			const glm::quat Turn = glm::normalize(glm::quat(
				Number(0.1f, 1.0f), glm::vec3(Number(-1.0f, 1.0f), Number(-1.0f, 1.0f), Number(-1.0f, 1.0f))));
			Occluders.push_back(
				Place(glm::vec3(Number(-12.0f, 12.0f), Number(-8.0f, 8.0f), Number(-20.0f, -4.0f))) *
				glm::mat4_cast(Turn) *
				glm::scale(glm::mat4(1.0f), glm::vec3(Number(0.5f, 9.0f), Number(0.5f, 9.0f), Number(0.5f, 9.0f))));
		}
		Fixture.Begin(1280, 720);
		for (const glm::mat4& World : Occluders)
		{
			Fixture.AddBox(World);
		}
		for (uint32 Index = 0; Index < 40; ++Index)
		{
			const glm::vec3 Middle(Number(-25.0f, 25.0f), Number(-14.0f, 14.0f), Number(-30.0f, -18.0f));
			if (!Fixture.IsHidden(Middle))
			{
				continue;
			}
			++NumHidden;
			// Rays from the camera to places in the box all end at an occluder, unless they leave the picture.
			for (uint32 Ray = 0; Ray < 50; ++Ray)
			{
				const glm::vec3 Goal =
					Middle + glm::vec3(Number(-0.5f, 0.5f), Number(-0.5f, 0.5f), Number(-0.5f, 0.5f));
				if (std::abs(Goal.y) > -Goal.z || std::abs(Goal.x) > -Goal.z * 1280.0f / 720.0f)
				{
					continue;
				}
				bool bMeets = false;
				for (const glm::mat4& World : Occluders)
				{
					const glm::mat4 ToBox = glm::inverse(World);
					bMeets = bMeets || RaycastMesh(Fixture.BoxGeometry,
												   Box,
												   glm::vec3(ToBox * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)),
												   glm::vec3(ToBox * glm::vec4(Goal, 0.0f)),
												   1.0f,
												   false);
				}
				CHECK(bMeets);
			}
		}
	}
	// The test is of no use otherwise.
	CHECK(NumHidden > 200);
}

TEST_CASE("Numbers that are none hide nothing and are not hidden")
{
	FOcclusionFixture Fixture;
	constexpr float NoNumber = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinite = std::numeric_limits<float>::infinity();
	for (const float Value : {NoNumber, Infinite, -Infinite, 1e30f})
	{
		Fixture.Begin();
		Fixture.AddBox(Place(glm::vec3(Value, 0.0f, -10.0f), glm::vec3(8.0f)));
		Fixture.AddBox(Place(glm::vec3(0.0f, 0.0f, Value), glm::vec3(8.0f)));
		CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
		Fixture.AddBox(Place(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(8.0f)));
		CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, Value)));
		CHECK_FALSE(Fixture.IsHidden(glm::vec3(Value, 0.0f, -20.0f)));
		CHECK(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -20.0f)));
	}
	// An image without a size.
	Fixture.Buffer.Begin(Fixture.View.GetViewProjectionMatrix(1.0f), 0, 0);
	Fixture.AddBox(Place(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(8.0f)));
	CHECK_FALSE(Fixture.IsHidden(glm::vec3(0.0f, 0.0f, -5.0f)));
}
