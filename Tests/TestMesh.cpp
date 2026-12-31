#include <doctest/doctest.h>

#include "Core/Components.h"
#include "Core/MeshData.h"

#include <cmath>

namespace
{
/** Every triangle's geometric normal must agree with its vertex normals (counter-clockwise = outward). */
void CheckOutwardWinding(const FMeshData& Mesh)
{
	for (uint32 Tri = 0; Tri < Mesh.GetNumTriangles(); ++Tri)
	{
		const FVertex& A = Mesh.Vertices[Mesh.Indices[Tri * 3 + 0]];
		const FVertex& B = Mesh.Vertices[Mesh.Indices[Tri * 3 + 1]];
		const FVertex& C = Mesh.Vertices[Mesh.Indices[Tri * 3 + 2]];
		const glm::vec3 Face = glm::cross(B.Position - A.Position, C.Position - A.Position);
		if (glm::length(Face) < 1e-6f)
		{
			continue; // Degenerate (sphere poles); contributes no surface.
		}
		CHECK(glm::dot(glm::normalize(Face), A.Normal + B.Normal + C.Normal) > 0.0f);
	}
}

void CheckUnitNormals(const FMeshData& Mesh)
{
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		CHECK(glm::length(Vertex.Normal) == doctest::Approx(1.0f).epsilon(1e-4));
	}
}

/**
 * Tangents are unit length, perpendicular to their normal and point where U grows across each triangle, and their
 * sign makes cross(Normal, Tangent) * w point up the texture (where V shrinks).
 */
void CheckTangents(const FMeshData& Mesh)
{
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		const glm::vec3 Tangent(Vertex.Tangent);
		CHECK(glm::length(Tangent) == doctest::Approx(1.0f).epsilon(1e-4));
		CHECK(std::abs(glm::dot(Tangent, Vertex.Normal)) < 1e-4f);
		CHECK(std::abs(Vertex.Tangent.w) == 1.0f);
	}
	for (uint32 Tri = 0; Tri < Mesh.GetNumTriangles(); ++Tri)
	{
		const FVertex* Corners[3] = {&Mesh.Vertices[Mesh.Indices[Tri * 3 + 0]],
									 &Mesh.Vertices[Mesh.Indices[Tri * 3 + 1]],
									 &Mesh.Vertices[Mesh.Indices[Tri * 3 + 2]]};
		const glm::vec3 Edge1 = Corners[1]->Position - Corners[0]->Position;
		const glm::vec3 Edge2 = Corners[2]->Position - Corners[0]->Position;
		const glm::vec2 Delta1 = Corners[1]->UV - Corners[0]->UV;
		const glm::vec2 Delta2 = Corners[2]->UV - Corners[0]->UV;
		const float Determinant = Delta1.x * Delta2.y - Delta2.x * Delta1.y;
		if (glm::length(glm::cross(Edge1, Edge2)) < 1e-6f || std::abs(Determinant) < 1e-9f)
		{
			continue;
		}
		const glm::vec3 AlongU = (Edge1 * Delta2.y - Edge2 * Delta1.y) / Determinant;
		const glm::vec3 AlongV = (Edge2 * Delta1.x - Edge1 * Delta2.x) / Determinant;
		for (const FVertex* Corner : Corners)
		{
			const glm::vec3 Tangent(Corner->Tangent);
			CHECK(glm::dot(Tangent, AlongU) > 0.0f);
			CHECK(glm::dot(glm::cross(Corner->Normal, Tangent) * Corner->Tangent.w, -AlongV) > 0.0f);
		}
	}
}
} // namespace

TEST_CASE("Box mesh has hard edged faces, correct bounds and outward winding")
{
	const FMeshData Box = FMeshPrimitives::CreateBox(glm::vec3(2.0f, 4.0f, 6.0f));
	CHECK(Box.IsValid());
	CHECK(Box.Vertices.size() == 24);
	CHECK(Box.Indices.size() == 36);
	CHECK(Box.GetNumTriangles() == 12);

	const FBounds Bounds = Box.ComputeBounds();
	CHECK(Bounds.Min == glm::vec3(-1.0f, -2.0f, -3.0f));
	CHECK(Bounds.Max == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(Bounds.GetCenter() == glm::vec3(0.0f));
	CHECK(Bounds.GetExtent() == glm::vec3(2.0f, 4.0f, 6.0f));

	CheckUnitNormals(Box);
	CheckOutwardWinding(Box);
}

TEST_CASE("Plane mesh faces up")
{
	const FMeshData Plane = FMeshPrimitives::CreatePlane(10.0f, 4.0f);
	CHECK(Plane.IsValid());
	CHECK(Plane.GetNumTriangles() == 2);
	CHECK(Plane.ComputeBounds().GetExtent() == glm::vec3(10.0f, 0.0f, 4.0f));
	for (const FVertex& Vertex : Plane.Vertices)
	{
		CHECK(Vertex.Normal == glm::vec3(0.0f, 1.0f, 0.0f));
	}
	CheckOutwardWinding(Plane);
}

TEST_CASE("Sphere mesh lies on its radius with outward winding")
{
	const FMeshData Sphere = FMeshPrimitives::CreateSphere(2.0f, 16, 8);
	CHECK(Sphere.IsValid());
	CHECK(Sphere.Vertices.size() == 17 * 9);
	CHECK(Sphere.GetNumTriangles() == 16 * 8 * 2);
	for (const FVertex& Vertex : Sphere.Vertices)
	{
		CHECK(glm::length(Vertex.Position) == doctest::Approx(2.0f).epsilon(1e-4));
	}
	CheckUnitNormals(Sphere);
	CheckOutwardWinding(Sphere);

	const FBounds Bounds = Sphere.ComputeBounds();
	CHECK(Bounds.Max.y == doctest::Approx(2.0f));
	CHECK(Bounds.Min.y == doctest::Approx(-2.0f));
}

TEST_CASE("Sphere clamps degenerate tessellation")
{
	const FMeshData Sphere = FMeshPrimitives::CreateSphere(1.0f, 0, 0);
	CHECK(Sphere.IsValid());
	CHECK(Sphere.GetNumTriangles() == 3 * 2 * 2);
}

TEST_CASE("Primitive meshes have tangents along U, and ComputeTangents finds the same ones")
{
	const FMeshData Box = FMeshPrimitives::CreateBox(glm::vec3(1.0f, 2.0f, 3.0f));
	const FMeshData Plane = FMeshPrimitives::CreatePlane(2.0f, 1.0f);
	const FMeshData Sphere = FMeshPrimitives::CreateSphere(1.0f, 12, 6);
	CheckTangents(Box);
	CheckTangents(Plane);
	CheckTangents(Sphere);
	// The sphere's texture wraps it seen from inside, so its tangents are mirrored.
	CHECK(Sphere.Vertices[20].Tangent.w == -1.0f);
	CHECK(Plane.Vertices[0].Tangent.w == 1.0f);

	// The box's tangents are written by hand; computing them gives the same, with no vertices added.
	FMeshData Computed = Box;
	for (FVertex& Vertex : Computed.Vertices)
	{
		Vertex.Tangent = glm::vec4(0.0f);
	}
	Computed.ComputeTangents();
	REQUIRE(Computed.Vertices.size() == Box.Vertices.size());
	for (size_t Index = 0; Index < Box.Vertices.size(); ++Index)
	{
		CHECK(glm::length(Computed.Vertices[Index].Tangent - Box.Vertices[Index].Tangent) < 1e-5f);
	}
}

TEST_CASE("Tangents split the vertices where mirrored texture coordinates meet")
{
	// Two quads side by side facing +Z, the second with its texture mirrored, sharing the middle edge's vertices.
	FMeshData Mesh;
	const glm::vec3 Up(0.0f, 0.0f, 1.0f);
	Mesh.Vertices = {{{0, 0, 0}, Up, {0, 1}, {}},
					 {{1, 0, 0}, Up, {1, 1}, {}},
					 {{2, 0, 0}, Up, {0, 1}, {}},
					 {{0, 1, 0}, Up, {0, 0}, {}},
					 {{1, 1, 0}, Up, {1, 0}, {}},
					 {{2, 1, 0}, Up, {0, 0}, {}}};
	Mesh.Indices = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
	Mesh.ComputeTangents();
	CHECK(Mesh.IsValid());
	REQUIRE(Mesh.Vertices.size() == 8);
	CheckTangents(Mesh);
	for (uint32 Corner = 0; Corner < 6; ++Corner)
	{
		CHECK(Mesh.Vertices[Mesh.Indices[Corner]].Tangent == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	}
	for (uint32 Corner = 6; Corner < 12; ++Corner)
	{
		CHECK(Mesh.Vertices[Mesh.Indices[Corner]].Tangent == glm::vec4(-1.0f, 0.0f, 0.0f, -1.0f));
	}
	// The copies are the shared vertices, with nothing else changed.
	CHECK(Mesh.Vertices[6].Position == glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK(Mesh.Vertices[7].Position == glm::vec3(1.0f, 1.0f, 0.0f));
	CHECK(Mesh.Vertices[7].UV == glm::vec2(1.0f, 0.0f));
}

TEST_CASE("Triangles without usable texture coordinates still give tangents perpendicular to the normal")
{
	FMeshData Mesh;
	const glm::vec3 Normal = glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f));
	Mesh.Vertices = {{{0, 0, 0}, Normal, {0.5f, 0.5f}, {}},
					 {{0, 0, 1}, Normal, {0.5f, 0.5f}, {}},
					 {{-1, 1, 0}, Normal, {0.5f, 0.5f}, {}}};
	Mesh.Indices = {0, 1, 2};
	Mesh.ComputeTangents();
	REQUIRE(Mesh.Vertices.size() == 3);
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		CHECK(glm::length(glm::vec3(Vertex.Tangent)) == doctest::Approx(1.0f));
		CHECK(std::abs(glm::dot(glm::vec3(Vertex.Tangent), Normal)) < 1e-6f);
		CHECK(Vertex.Tangent.w == 1.0f);
	}

	// Meshes that are not valid are left alone.
	FMeshData Broken = Mesh;
	Broken.Indices.push_back(0);
	Broken.ComputeTangents();
	CHECK(Broken.Vertices.size() == 3);
}

TEST_CASE("Mesh validation rejects broken meshes")
{
	FMeshData Mesh;
	CHECK_FALSE(Mesh.IsValid());
	CHECK(Mesh.ComputeBounds().GetExtent() == glm::vec3(0.0f));

	Mesh = FMeshPrimitives::CreateBox(glm::vec3(1.0f));
	Mesh.Indices.pop_back();
	CHECK_FALSE(Mesh.IsValid()); // Not a multiple of three.

	Mesh = FMeshPrimitives::CreateBox(glm::vec3(1.0f));
	Mesh.Indices[5] = 999;
	CHECK_FALSE(Mesh.IsValid()); // Out of range.
}

TEST_CASE("Camera projection maps depth to 0..1 with +Y up")
{
	FCameraComponent Camera;
	Camera.FovYDegrees = 90.0f;
	Camera.NearPlane = 1.0f;
	Camera.FarPlane = 100.0f;
	const glm::mat4 Projection = Camera.GetProjectionMatrix(2.0f);

	const glm::vec4 Near = Projection * glm::vec4(0.0f, 0.0f, -1.0f, 1.0f);
	const glm::vec4 Far = Projection * glm::vec4(0.0f, 0.0f, -100.0f, 1.0f);
	CHECK(Near.z / Near.w == doctest::Approx(0.0f).epsilon(1e-4));
	CHECK(Far.z / Far.w == doctest::Approx(1.0f).epsilon(1e-4));
	CHECK(Near.x / Near.w == doctest::Approx(0.0f));

	// World-up appears at positive NDC y (NVRHI maps +Y NDC to the top of the image).
	const glm::vec4 Up = Projection * glm::vec4(0.0f, 1.0f, -1.0f, 1.0f);
	CHECK(Up.y / Up.w == doctest::Approx(1.0f).epsilon(1e-4));

	// At 90 degrees vertical FOV and aspect 2, x = 2 is the screen edge.
	const glm::vec4 Right = Projection * glm::vec4(2.0f, 0.0f, -1.0f, 1.0f);
	CHECK(Right.x / Right.w == doctest::Approx(1.0f).epsilon(1e-4));
}

TEST_CASE("New components have sane defaults")
{
	const FMeshRendererComponent Renderer;
	CHECK(Renderer.MeshId == InvalidMeshId);
	CHECK(Renderer.BaseColor == glm::vec4(1.0f));
	const FDirectionalLightComponent Light;
	CHECK(Light.Intensity == 1.0f);
}

TEST_CASE("A ray meets the closest front of a mesh within its reach")
{
	const FMeshData Box = FMeshPrimitives::CreateBox(glm::vec3(1.0f));
	FMeshGeometry Geometry;
	for (const FVertex& Vertex : Box.Vertices)
	{
		Geometry.Positions.push_back(Vertex.Position);
	}
	Geometry.Indices = Box.Indices;
	const FBounds Bounds = Box.ComputeBounds();
	const auto Raycast = [&](const glm::vec3& Origin, const glm::vec3& Direction, float Max, bool bBothSides)
	{ return RaycastMesh(Geometry, Bounds, Origin, Direction, Max, bBothSides); };
	constexpr float Far = 1000.0f;

	const std::optional<FMeshRayHit> Top = Raycast({0.2f, 3.0f, -0.1f}, {0.0f, -1.0f, 0.0f}, Far, false);
	REQUIRE(Top.has_value());
	CHECK(Top->Distance == doctest::Approx(2.5f));
	CHECK(glm::distance(glm::normalize(Top->Normal), glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-6f);

	// In parts of the direction, whatever its length, and at an angle.
	const std::optional<FMeshRayHit> Side = Raycast({-2.5f, 0.1f, 0.0f}, {4.0f, 0.0f, 0.4f}, Far, false);
	REQUIRE(Side.has_value());
	CHECK(Side->Distance == doctest::Approx(0.5f));
	CHECK(glm::distance(glm::normalize(Side->Normal), glm::vec3(-1.0f, 0.0f, 0.0f)) < 1e-6f);

	// Beside it, away from it, and not far enough.
	CHECK_FALSE(Raycast({0.6f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, Far, false).has_value());
	CHECK_FALSE(Raycast({0.0f, 3.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, Far, false).has_value());
	CHECK_FALSE(Raycast({0.0f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 2.4f, false).has_value());

	// From inside there are only backs, whose normal is towards the ray.
	CHECK_FALSE(Raycast(glm::vec3(0.0f), {0.0f, -1.0f, 0.0f}, Far, false).has_value());
	const std::optional<FMeshRayHit> Inside = Raycast(glm::vec3(0.0f), {0.0f, -1.0f, 0.0f}, Far, true);
	REQUIRE(Inside.has_value());
	CHECK(Inside->Distance == doctest::Approx(0.5f));
	CHECK(Inside->Normal.y > 0.0f);

	// A flat mesh has a box without height.
	const FMeshData Plane = FMeshPrimitives::CreatePlane(10.0f, 10.0f);
	Geometry.Positions.clear();
	for (const FVertex& Vertex : Plane.Vertices)
	{
		Geometry.Positions.push_back(Vertex.Position);
	}
	Geometry.Indices = Plane.Indices;
	const FBounds Flat = Plane.ComputeBounds();
	const std::optional<FMeshRayHit> Ground =
		RaycastMesh(Geometry, Flat, {1.3f, 7.7f, -2.1f}, {0.1f, -0.7f, 0.3f}, Far, false);
	REQUIRE(Ground.has_value());
	CHECK(Ground->Distance == doctest::Approx(11.0f));
	CHECK_FALSE(RaycastMesh(FMeshGeometry(), Flat, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, Far, true).has_value());
}
