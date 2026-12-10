#include <doctest/doctest.h>

#include "Core/MeshImport.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace
{
FMeshImportResult Import(std::string_view Text, std::string_view FileName)
{
	return ImportMeshFromMemory(reinterpret_cast<const uint8*>(Text.data()), Text.size(), FileName);
}

bool Near(const glm::vec3& A, const glm::vec3& B, float Tolerance = 1e-4f)
{
	return glm::length(A - B) <= Tolerance;
}

/** True when a vertex at Position exists, with the given normal. */
bool HasVertex(const FMeshData& Mesh, const glm::vec3& Position, const glm::vec3& Normal)
{
	return std::any_of(Mesh.Vertices.begin(),
					   Mesh.Vertices.end(),
					   [&](const FVertex& Vertex)
					   { return Near(Vertex.Position, Position) && Near(Vertex.Normal, Normal); });
}

/** Every triangle winds counter-clockwise around the side its vertex normals face (outward), and normals are unit. */
void CheckFacesPointOutward(const FMeshData& Mesh)
{
	REQUIRE(Mesh.IsValid());
	for (uint32 Triangle = 0; Triangle < Mesh.GetNumTriangles(); ++Triangle)
	{
		const FVertex& A = Mesh.Vertices[Mesh.Indices[Triangle * 3]];
		const FVertex& B = Mesh.Vertices[Mesh.Indices[Triangle * 3 + 1]];
		const FVertex& C = Mesh.Vertices[Mesh.Indices[Triangle * 3 + 2]];
		const glm::vec3 FaceNormal = glm::cross(B.Position - A.Position, C.Position - A.Position);
		CAPTURE(Triangle);
		for (const FVertex* Vertex : {&A, &B, &C})
		{
			CHECK(glm::dot(FaceNormal, Vertex->Normal) > 0.0f);
			CHECK(glm::length(Vertex->Normal) == doctest::Approx(1.0f));
		}
	}
}

// A unit quad in the XZ plane facing +Y, with texture coordinates counted from the bottom as model files do.
constexpr std::string_view QuadObj = R"(# A quad
v 0 0 0
v 1 0 0
v 1 0 -1
v 0 0 -1
vt 0 0
vt 1 0
vt 1 1
vt 0 1
vn 0 1 0
f 1/1/1 2/2/1 3/3/1 4/4/1
)";

/**
 * An ASCII FBX file set up as Z up, in centimetres (UnitScaleFactor 1), with two models of one triangle facing +Z
 * (up): one moved 100 cm up, and one moved 100 cm along X and mirrored along X by a negative scale.
 */
constexpr std::string_view ZUpCentimetresFbx = R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
	Creator: "Polygon Pounder tests"
}
GlobalSettings:  {
	Version: 1000
	Properties70:  {
		P: "UpAxis", "int", "Integer", "",2
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",1
		P: "FrontAxisSign", "int", "Integer", "",-1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "OriginalUpAxis", "int", "Integer", "",2
		P: "OriginalUpAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",1
		P: "OriginalUnitScaleFactor", "double", "Number", "",1
	}
}
Objects:  {
	Geometry: 100, "Geometry::Triangle", "Mesh" {
		Vertices: *9 {
			a: 0,0,0,100,0,0,0,100,0
		}
		PolygonVertexIndex: *3 {
			a: 0,1,-3
		}
		GeometryVersion: 124
	}
	Model: 200, "Model::Raised", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Translation", "Lcl Translation", "", "A",0,0,100
		}
	}
	Model: 300, "Model::Mirrored", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Translation", "Lcl Translation", "", "A",100,0,0
			P: "Lcl Scaling", "Lcl Scaling", "", "A",-1,1,1
		}
	}
}
Connections:  {
	C: "OO",200,0
	C: "OO",300,0
	C: "OO",100,200
	C: "OO",100,300
}
)";
} // namespace

TEST_CASE("An OBJ quad imports with its normals, texture rows counted from the top and shared corners")
{
	const FMeshImportResult Result = Import(QuadObj, "Quad.obj");
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	CHECK(Result.Error.empty());
	CHECK(Result.Warnings.empty());
	const FMeshData& Mesh = *Result.Mesh;
	CHECK(Mesh.Vertices.size() == 4);
	CHECK(Mesh.GetNumTriangles() == 2);
	CheckFacesPointOutward(Mesh);
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		CHECK(Near(Vertex.Normal, glm::vec3(0.0f, 1.0f, 0.0f)));
		// The file's v = 0 row (the bottom of the image, at z = 0) is the engine's v = 1.
		CHECK(Vertex.UV.x == doctest::Approx(Vertex.Position.x));
		CHECK(Vertex.UV.y == doctest::Approx(1.0f + Vertex.Position.z));
	}
	const FBounds Bounds = Mesh.ComputeBounds();
	CHECK(Near(Bounds.Min, glm::vec3(0.0f, 0.0f, -1.0f)));
	CHECK(Near(Bounds.Max, glm::vec3(1.0f, 0.0f, 0.0f)));

	// The extension picks the format in any case.
	CHECK(Import(QuadObj, "QUAD.OBJ").Mesh.has_value());
}

TEST_CASE("Polygons are triangulated, every object is kept, and missing normals face the way the faces do")
{
	// A pentagon facing +Z, and a triangle facing +X in an object of its own; no normals, no texture coordinates.
	const FMeshImportResult Result = Import(R"(o Pentagon
v 0 0 0
v 2 0 0
v 3 1 0
v 1 2 0
v -1 1 0
f 1 2 3 4 5
o Side
v 0 0 5
v 0 1 5
v 0 0 6
f 6 7 8
)",
											"Shapes.obj");
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	const FMeshData& Mesh = *Result.Mesh;
	CHECK(Mesh.GetNumTriangles() == 4);
	CheckFacesPointOutward(Mesh);
	CHECK(Mesh.Vertices.size() == 8);
	CHECK(HasVertex(Mesh, glm::vec3(3.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)));
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, 5.0f), glm::vec3(1.0f, 0.0f, 0.0f)));
	for (const FVertex& Vertex : Mesh.Vertices)
	{
		CHECK(Vertex.UV == glm::vec2(0.0f));
	}
}

TEST_CASE("FBX models are placed by their nodes and converted to metres with +Y up, mirrored ones still facing out")
{
	const FMeshImportResult Result = Import(ZUpCentimetresFbx, "Triangles.fbx");
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	const FMeshData& Mesh = *Result.Mesh;
	CHECK(Mesh.GetNumTriangles() == 2);
	CheckFacesPointOutward(Mesh);
	// Z up becomes Y up, and the file's -Y (towards the viewer) becomes +Z: (x, y, z) in the file is (x, z, -y).
	// The raised triangle is 1 m up, its corners 1 m along X and 1 m along the file's Y (-Z here), facing up.
	const glm::vec3 Up(0.0f, 1.0f, 0.0f);
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(1.0f, 1.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, -1.0f), Up));
	// The mirrored one points the other way along X from x = 1 m, on the ground, and still faces up.
	CHECK(HasVertex(Mesh, glm::vec3(1.0f, 0.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 0.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(1.0f, 0.0f, -1.0f), Up));
}

TEST_CASE("Zero normals face the way their triangle does, and triangles with positions out of range are skipped")
{
	// 1e999 does not fit a float: the second triangle has a corner at infinity.
	const FMeshImportResult Result = Import(R"(v 0 0 0
v 1 0 0
v 0 1 0
v 1e999 0 0
vn 0 0 0
f 1//1 2//1 3//1
f 1//1 4//1 3//1
)",
											"Damaged.obj");
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	CHECK(Result.Mesh->GetNumTriangles() == 1);
	CheckFacesPointOutward(*Result.Mesh);
	CHECK(HasVertex(*Result.Mesh, glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)));
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0] == "Damaged.obj: skipped 1 triangles with positions that are not finite numbers");
}

TEST_CASE("Points and lines are skipped with a warning")
{
	const FMeshImportResult Result = Import(R"(v 0 0 0
v 1 0 0
v 0 1 0
f 1 2 3
l 1 2
p 3
)",
											"Mixed.obj");
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	CHECK(Result.Mesh->GetNumTriangles() == 1);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0] == "Mixed.obj: skipped 2 points and lines (faces with fewer than three corners)");
}

TEST_CASE("Files that are not models, cannot be read or have nothing to draw import nothing and say why")
{
	const FMeshImportResult Text = Import(QuadObj, "Quad.txt");
	CHECK_FALSE(Text.Mesh.has_value());
	CHECK(Text.Error == "'Quad.txt' is not a model file: meshes load from .fbx and .obj files");
	CHECK(Import(QuadObj, "Quad").Error == "'Quad' is not a model file: meshes load from .fbx and .obj files");
	CHECK(Import(QuadObj, "Models.obj/Quad").Error ==
		  "'Models.obj/Quad' is not a model file: meshes load from .fbx and .obj files");

	const FMeshImportResult Garbage = Import("This is not a model at all", "Broken.fbx");
	CHECK_FALSE(Garbage.Mesh.has_value());
	CHECK(Garbage.Error.rfind("Cannot read 'Broken.fbx': ", 0) == 0);
	CHECK(Import("", "Empty.fbx").Error.rfind("Cannot read 'Empty.fbx': ", 0) == 0);

	CHECK(Import("v 0 0 0\nv 1 0 0\n", "Points.obj").Error == "'Points.obj' has no triangles to draw");
	CHECK(Import("", "Empty.obj").Error == "'Empty.obj' has no triangles to draw");
}

TEST_CASE("Model files are read from disk, with any characters in their names")
{
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() / "pp_test_mesh_import";
	std::filesystem::remove_all(Folder);
	std::filesystem::create_directories(Folder);
	const std::filesystem::path File = Folder / std::filesystem::path(u8"Würfel.obj");
	{
		std::ofstream Stream(File, std::ios::binary);
		Stream << QuadObj;
	}
	const FMeshImportResult Result = ImportMeshFromFile(File);
	REQUIRE_MESSAGE(Result.Mesh.has_value(), Result.Error);
	CHECK(Result.Mesh->GetNumTriangles() == 2);

	const FMeshImportResult Missing = ImportMeshFromFile(Folder / "Missing.obj");
	CHECK_FALSE(Missing.Mesh.has_value());
	CHECK(Missing.Error.rfind("Cannot read ", 0) == 0);
	CHECK(Missing.Error.find("Missing.obj") != std::string::npos);
	std::filesystem::remove_all(Folder);
}
