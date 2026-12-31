#include "Core/Components.h"
#include "Core/Scene.h"
#include "Physics/ColliderSurfaces.h"

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <vector>

// The surfaces of colliders as navigation reads them (MakeColliderSurfaceSource).

namespace
{
/** A wedge 2 m long and wide, rising from the ground at X = -1 to 1 m at X = 1: 2 cubic metres. */
FMeshGeometry MakeRamp()
{
	FMeshGeometry Geometry;
	Geometry.Positions = {{-1, 0, -1}, {1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 1, -1}, {1, 1, 1}};
	Geometry.Indices = {0, 2, 5, 0, 5, 4, 0, 1, 3, 0, 3, 2, 1, 4, 5, 1, 5, 3, 0, 4, 1, 2, 3, 5};
	return Geometry;
}

struct FSurfaceFixture
{
	FScene Scene;
	FMeshGeometry Ramp = MakeRamp();
	FColliderSurfaceSource Source =
		MakeColliderSurfaceSource([this](uint32 MeshId) { return MeshId == 0 ? &Ramp : nullptr; });
	FEntity Entity = Scene.CreateEntity("Thing");
	FColliderSurface Surface;

	explicit FSurfaceFixture(EColliderShape Shape)
	{
		FColliderComponent& Collider = Scene.GetRegistry().AddComponent<FColliderComponent>(Entity);
		Collider.Shape = Shape;
		Collider.MeshId = 0;
	}

	FTransformComponent& Transform() { return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity); }
	FColliderComponent& Collider() { return Scene.GetRegistry().GetComponent<FColliderComponent>(Entity); }

	bool Read() { return Source(Scene, Entity, Surface); }

	/** What the surface encloses: negative if its triangles face inwards. */
	float GetVolume() const
	{
		float Volume = 0.0f;
		for (size_t Index = 0; Index + 2 < Surface.Corners.size(); Index += 3)
		{
			Volume +=
				glm::dot(Surface.Corners[Index], glm::cross(Surface.Corners[Index + 1], Surface.Corners[Index + 2])) /
				6.0f;
		}
		return Volume;
	}

	void CheckBounds(const glm::vec3& Min, const glm::vec3& Max, float Tolerance = 0.01f) const
	{
		REQUIRE_FALSE(Surface.Corners.empty());
		CHECK(Surface.Corners.size() % 3 == 0);
		glm::vec3 First = Surface.Corners.front();
		glm::vec3 Last = First;
		for (const glm::vec3& Corner : Surface.Corners)
		{
			First = glm::min(First, Corner);
			Last = glm::max(Last, Corner);
		}
		CAPTURE(First.x);
		CAPTURE(First.y);
		CAPTURE(First.z);
		CAPTURE(Last.x);
		CAPTURE(Last.y);
		CAPTURE(Last.z);
		CHECK(glm::all(glm::lessThan(glm::abs(First - Min), glm::vec3(Tolerance))));
		CHECK(glm::all(glm::lessThan(glm::abs(Last - Max), glm::vec3(Tolerance))));
	}
};
} // namespace

TEST_CASE("The surface of a box is where the box is, moved, turned and scaled")
{
	FSurfaceFixture Fixture(EColliderShape::Box);
	Fixture.Collider().HalfExtents = glm::vec3(1.0f, 0.5f, 2.0f);
	REQUIRE(Fixture.Read());
	CHECK(Fixture.Surface.bConvex);
	Fixture.CheckBounds(glm::vec3(-1.0f, -0.5f, -2.0f), glm::vec3(1.0f, 0.5f, 2.0f));
	CHECK(Fixture.GetVolume() == doctest::Approx(8.0f).epsilon(0.01));

	Fixture.Collider().Offset = glm::vec3(0.0f, 1.0f, 1.0f);
	Fixture.Transform().Position = glm::vec3(10.0f, 0.0f, 0.0f);
	Fixture.Transform().Scale = glm::vec3(2.0f, 1.0f, 1.0f);
	// Its X points to -Z then, and its Z to X.
	Fixture.Transform().Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	REQUIRE(Fixture.Read());
	Fixture.CheckBounds(glm::vec3(9.0f, 0.5f, -2.0f), glm::vec3(13.0f, 1.5f, 2.0f));
	CHECK(Fixture.GetVolume() == doctest::Approx(16.0f).epsilon(0.01));
}

TEST_CASE("The surfaces of round shapes come close to them")
{
	FSurfaceFixture Fixture(EColliderShape::Sphere);
	Fixture.Collider().HalfExtents = glm::vec3(1.0f);
	Fixture.Transform().Position = glm::vec3(0.0f, 3.0f, 0.0f);
	REQUIRE(Fixture.Read());
	CHECK(Fixture.Surface.bConvex);
	Fixture.CheckBounds(glm::vec3(-1.0f, 2.0f, -1.0f), glm::vec3(1.0f, 4.0f, 1.0f), 0.05f);
	CHECK(Fixture.GetVolume() == doctest::Approx(4.19f).epsilon(0.1));
}

TEST_CASE("The surface of a mesh is scaled, moved and mirrored with its entity, and faces outwards")
{
	for (const EColliderShape Shape : {EColliderShape::Mesh, EColliderShape::ConvexHull})
	{
		CAPTURE(static_cast<int32>(Shape));
		FSurfaceFixture Fixture(Shape);
		REQUIRE(Fixture.Read());
		CHECK(Fixture.Surface.bConvex == (Shape == EColliderShape::ConvexHull));
		Fixture.CheckBounds(glm::vec3(-1.0f, 0.0f, -1.0f), glm::vec3(1.0f), 0.03f);
		CHECK(Fixture.GetVolume() == doctest::Approx(2.0f).epsilon(0.03));

		Fixture.Transform().Position = glm::vec3(0.0f, 5.0f, 0.0f);
		Fixture.Transform().Scale = glm::vec3(2.0f, 3.0f, 1.0f);
		Fixture.Collider().Offset = glm::vec3(1.0f, 0.0f, 0.0f);
		REQUIRE(Fixture.Read());
		Fixture.CheckBounds(glm::vec3(0.0f, 5.0f, -1.0f), glm::vec3(4.0f, 8.0f, 1.0f), 0.06f);
		CHECK(Fixture.GetVolume() == doctest::Approx(12.0f).epsilon(0.03));

		// Mirrored, it rises towards -X.
		Fixture.Transform().Position = glm::vec3(0.0f);
		Fixture.Transform().Scale = glm::vec3(-1.0f, 2.0f, 1.0f);
		Fixture.Collider().Offset = glm::vec3(0.0f);
		REQUIRE(Fixture.Read());
		Fixture.CheckBounds(glm::vec3(-1.0f, 0.0f, -1.0f), glm::vec3(1.0f, 2.0f, 1.0f), 0.05f);
		CHECK(Fixture.GetVolume() == doctest::Approx(4.0f).epsilon(0.03));
		for (const glm::vec3& Corner : Fixture.Surface.Corners)
		{
			CHECK((Corner.y < 1.0f || Corner.x < 0.0f));
		}
	}
}

TEST_CASE("A collider without a shape has no surface, and nothing is left of the last one")
{
	FSurfaceFixture Fixture(EColliderShape::Mesh);
	REQUIRE(Fixture.Read());
	Fixture.Collider().MeshId = 7;
	CHECK_FALSE(Fixture.Read());
	CHECK(Fixture.Surface.Corners.empty());
}
