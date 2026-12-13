#include <doctest/doctest.h>

#include "EmbeddedFbx.h"

#include "Core/MeshImport.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

bool Near(const glm::vec4& A, const glm::vec4& B, float Tolerance = 1e-4f)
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
 * An ASCII FBX file set up as Z up, in centimetres (UnitScaleFactor 1), with three models of one triangle facing +Z
 * (up): Raised, moved 100 cm up; Mast, a child of Raised moved 100 cm along the file's Y; and Mirrored, moved 100 cm
 * along X and mirrored along X by a negative scale.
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
	Model: 250, "Model::Mast", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Translation", "Lcl Translation", "", "A",0,100,0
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
	C: "OO",250,200
	C: "OO",300,0
	C: "OO",100,200
	C: "OO",100,250
	C: "OO",100,300
}
)";

// Two objects: a panel whose left half is red and right half blue (textured), and a red plank.
constexpr std::string_view PaintedObj = R"(mtllib Paints.mtl
o Panel
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
v 2 0 0
v 2 1 0
usemtl Red
f 1 2 3 4
usemtl Blue
f 2 5 6 3
o Plank
v 0 0 1
v 1 0 1
v 1 0 2
usemtl Red
f 7 8 9
)";

constexpr std::string_view PaintsMtl = R"(newmtl Red
Kd 1 0 0
newmtl Blue
Kd 0 0 1
map_Kd Textures\Blue.png
)";

// A textured quad facing +Z (texture rows counted from the bottom, as files do) with every map a material can have.
constexpr std::string_view GlowObj = R"(mtllib Glow.mtl
o Sign
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
usemtl Glow
f 1/1 2/2 3/3 4/4
)";

constexpr std::string_view GlowMtl = R"(newmtl Glow
Kd 0.5 0.5 0.5
map_Kd Glow.png
Pm 0.5
map_Pm Maps/Metal.png
map_Pr Maps/Rough.png
norm Maps/Bumps.png
Ke 2 1 0
map_Ke Glow.png
)";

/** A Z up FBX triangle whose Phong material has a diffuse colour and a normal map, and shines orange. */
constexpr std::string_view TexturedFbx = R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
	Creator: "Polygon Pounder tests"
}
Objects:  {
	Geometry: 100, "Geometry::Triangle", "Mesh" {
		Vertices: *9 {
			a: 0,0,0,1,0,0,0,1,0
		}
		PolygonVertexIndex: *3 {
			a: 0,1,-3
		}
		GeometryVersion: 124
	}
	Model: 200, "Model::Shield", "Mesh" {
		Version: 232
	}
	Material: 300, "Material::Paint", "" {
		Version: 102
		ShadingModel: "phong"
		Properties70:  {
			P: "DiffuseColor", "Color", "", "A",0.8,0.8,0.8
			P: "EmissiveColor", "Color", "", "A",1,0.5,0
			P: "EmissiveFactor", "Number", "", "A",3
		}
	}
	Texture: 400, "Texture::Wood", "" {
		Type: "TextureVideoClip"
		FileName: "C:\Art\Wood.png"
		RelativeFilename: "Textures\Wood.png"
	}
	Texture: 401, "Texture::Bumps", "" {
		Type: "TextureVideoClip"
		FileName: "C:\Art\Bumps.png"
		RelativeFilename: "Textures\Bumps.png"
	}
}
Connections:  {
	C: "OO",200,0
	C: "OO",100,200
	C: "OO",300,200
	C: "OP",400,300, "DiffuseColor"
	C: "OP",401,300, "NormalMap"
}
)";

FModelImportResult ImportModel(std::string_view Text, std::string_view FileName, const FModelFileReader& ReadFile = {})
{
	return ImportModelFromMemory(reinterpret_cast<const uint8*>(Text.data()), Text.size(), FileName, ReadFile);
}

/** Where a part's corners end up, through its node and the node's ancestors. */
std::vector<glm::vec3> GetWorldPositions(const FModelData& Model, const FModelPart& Part)
{
	glm::mat4 ToWorld(1.0f);
	for (int32 Node = Part.Node; Node >= 0; Node = Model.Nodes[static_cast<size_t>(Node)].Parent)
	{
		const FModelNode& Each = Model.Nodes[static_cast<size_t>(Node)];
		CHECK(Each.Parent < Node);
		ToWorld = glm::translate(glm::mat4(1.0f), Each.Position) * glm::mat4_cast(Each.Rotation) *
				  glm::scale(glm::mat4(1.0f), Each.Scale) * ToWorld;
	}
	std::vector<glm::vec3> Positions;
	for (const FVertex& Vertex : Part.Mesh.Vertices)
	{
		Positions.push_back(glm::vec3(ToWorld * glm::vec4(Vertex.Position, 1.0f)));
	}
	return Positions;
}

bool Contains(const std::vector<glm::vec3>& Positions, const glm::vec3& Position)
{
	return std::any_of(Positions.begin(), Positions.end(), [&](const glm::vec3& Each) { return Near(Each, Position); });
}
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
	CHECK(Mesh.GetNumTriangles() == 3);
	CheckFacesPointOutward(Mesh);
	// Z up becomes Y up, and the file's -Y (towards the viewer) becomes +Z: (x, y, z) in the file is (x, z, -y).
	// The raised triangle is 1 m up, its corners 1 m along X and 1 m along the file's Y (-Z here), facing up.
	const glm::vec3 Up(0.0f, 1.0f, 0.0f);
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(1.0f, 1.0f, 0.0f), Up));
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, -1.0f), Up));
	// The mast is 1 m further along the file's Y, so 1 m further along -Z.
	CHECK(HasVertex(Mesh, glm::vec3(0.0f, 1.0f, -2.0f), Up));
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

TEST_CASE("A model keeps its objects as nodes, and a part per material with the material library's values")
{
	std::vector<std::string> Asked;
	const FModelFileReader ReadFile = [&Asked](std::string_view Path) -> std::optional<std::vector<uint8>>
	{
		Asked.emplace_back(Path);
		return Path == "Paints.mtl" ? std::optional(std::vector<uint8>(PaintsMtl.begin(), PaintsMtl.end()))
									: std::nullopt;
	};
	const FModelImportResult Result = ImportModel(PaintedObj, "Painted.obj", ReadFile);
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	CHECK(Result.Warnings.empty());
	CHECK(Asked == std::vector<std::string>{"Paints.mtl"});
	const FModelData& Model = *Result.Model;
	REQUIRE(Model.Nodes.size() == 2);
	CHECK(Model.Nodes[0].Name == "Panel");
	CHECK(Model.Nodes[1].Name == "Plank");
	CHECK(Model.Nodes[0].Parent == -1);
	CHECK(Model.Nodes[1].Parent == -1);

	REQUIRE(Model.Parts.size() == 3);
	CHECK(Model.Parts[0].Name == "Panel/0");
	CHECK(Model.Parts[1].Name == "Panel/1");
	CHECK(Model.Parts[2].Name == "Plank");
	CHECK(Model.Parts[0].Node == 0);
	CHECK(Model.Parts[2].Node == 1);
	CHECK(Model.Parts[0].Mesh.GetNumTriangles() == 2);
	CHECK(Model.Parts[1].Mesh.GetNumTriangles() == 2);
	CHECK(Model.Parts[2].Mesh.GetNumTriangles() == 1);
	CHECK(Model.FindPart("Panel/1") == &Model.Parts[1]);
	CHECK(Model.FindPart("Panel") == nullptr);

	// The red material is shared by the panel's left half and the plank.
	REQUIRE(Model.Materials.size() == 2);
	CHECK(Model.Parts[0].Material == Model.Parts[2].Material);
	const FModelMaterial& Red = Model.Materials[static_cast<size_t>(Model.Parts[0].Material)];
	const FModelMaterial& Blue = Model.Materials[static_cast<size_t>(Model.Parts[1].Material)];
	CHECK(Red.Name == "Red");
	CHECK(Red.BaseColor == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	CHECK_FALSE(Red.BaseColorTexture.IsSet());
	CHECK(Blue.Name == "Blue");
	CHECK(Blue.BaseColor == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
	CHECK(Blue.BaseColorTexture.File == "Textures/Blue.png");
	const std::vector<glm::vec3> RightHalf = GetWorldPositions(Model, Model.Parts[1]);
	CHECK(Contains(RightHalf, glm::vec3(2.0f, 1.0f, 0.0f)));
	CHECK_FALSE(Contains(RightHalf, glm::vec3(0.0f, 0.0f, 0.0f)));
}

TEST_CASE("Part names do not depend on the material library, which is also found by the model's own name")
{
	// Without a reader the materials keep their names but not their values.
	const FModelImportResult Plain = ImportModel(PaintedObj, "Painted.obj");
	REQUIRE_MESSAGE(Plain.Model.has_value(), Plain.Error);
	REQUIRE(Plain.Model->Parts.size() == 3);
	CHECK(Plain.Model->Parts[1].Name == "Panel/1");
	CHECK(Plain.Model->Materials[static_cast<size_t>(Plain.Model->Parts[1].Material)].Name == "Blue");

	// A library that cannot be read is a warning.
	const FModelFileReader Nothing = [](std::string_view) -> std::optional<std::vector<uint8>> { return std::nullopt; };
	const FModelImportResult Missing = ImportModel(PaintedObj, "Painted.obj", Nothing);
	REQUIRE(Missing.Model.has_value());
	CHECK(Missing.Warnings == std::vector<std::string>{"Painted.obj: cannot read its material library 'Paints.mtl'"});

	// Without an mtllib line, the .mtl of the model's name is used.
	const std::string WithoutLibrary(PaintedObj.substr(PaintedObj.find('\n') + 1));
	std::vector<std::string> Asked;
	const FModelFileReader ByName = [&Asked](std::string_view Path) -> std::optional<std::vector<uint8>>
	{
		Asked.emplace_back(Path);
		return std::vector<uint8>(PaintsMtl.begin(), PaintsMtl.end());
	};
	const FModelImportResult Found = ImportModel(WithoutLibrary, "Models/Painted.obj", ByName);
	REQUIRE(Found.Model.has_value());
	CHECK(Found.Warnings.empty());
	CHECK(Asked == std::vector<std::string>{"Painted.mtl"});
	CHECK(Found.Model->Materials[static_cast<size_t>(Found.Model->Parts[1].Material)].BaseColor ==
		  glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
}

TEST_CASE("Model nodes keep their hierarchy, and their transforms place the parts as the merged mesh has them")
{
	const FModelImportResult Result = ImportModel(ZUpCentimetresFbx, "Triangles.fbx");
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	const FModelData& Model = *Result.Model;
	REQUIRE(Model.Nodes.size() == 3);
	CHECK(Model.Nodes[0].Name == "Raised");
	CHECK(Model.Nodes[1].Name == "Mast");
	CHECK(Model.Nodes[1].Parent == 0);
	CHECK(Model.Nodes[2].Name == "Mirrored");
	CHECK(Model.Nodes[2].Parent == -1);
	// Converted to metres with +Y up in the nodes themselves: nothing is left on an outer node.
	CHECK(Near(Model.Nodes[0].Position, glm::vec3(0.0f, 1.0f, 0.0f)));
	CHECK(Near(Model.Nodes[2].Position, glm::vec3(1.0f, 0.0f, 0.0f)));

	REQUIRE(Model.Parts.size() == 3);
	CHECK(Model.Parts[0].Name == "Raised");
	CHECK(Model.Parts[1].Name == "Mast");
	CHECK(Model.Parts[2].Name == "Mirrored");
	CHECK(Model.Materials.empty());
	CHECK(Model.Parts[0].Material == -1);
	const std::vector<glm::vec3> Mast = GetWorldPositions(Model, Model.Parts[1]);
	CHECK(Contains(Mast, glm::vec3(0.0f, 1.0f, -1.0f)));
	CHECK(Contains(Mast, glm::vec3(1.0f, 1.0f, -1.0f)));
	CHECK(Contains(Mast, glm::vec3(0.0f, 1.0f, -2.0f)));
	const std::vector<glm::vec3> Mirrored = GetWorldPositions(Model, Model.Parts[2]);
	CHECK(Contains(Mirrored, glm::vec3(0.0f, 0.0f, 0.0f)));
	CHECK(Contains(Mirrored, glm::vec3(1.0f, 0.0f, -1.0f)));
	// The mirroring is the node's (a negative scale, which the renderer draws inside out correctly), not the mesh's.
	CHECK(glm::determinant(glm::mat3(glm::mat4_cast(Model.Nodes[2].Rotation)) *
						   glm::mat3(glm::scale(glm::mat4(1.0f), Model.Nodes[2].Scale))) < 0.0f);
}

TEST_CASE("Parts of nodes with the same name are told apart, and unnamed nodes are called Node")
{
	const FModelImportResult Result = ImportModel(R"(o Board
v 0 0 0
v 1 0 0
v 0 1 0
f 1 2 3
o Board
v 0 0 1
v 1 0 1
v 0 1 1
f 4 5 6
)",
												  "Boards.obj");
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	REQUIRE(Result.Model->Parts.size() == 2);
	CHECK(Result.Model->Parts[0].Name == "Board");
	CHECK(Result.Model->Parts[1].Name == "Board (2)");

	const FModelImportResult Unnamed = ImportModel(QuadObj, "Quad.obj");
	REQUIRE_MESSAGE(Unnamed.Model.has_value(), Unnamed.Error);
	REQUIRE(Unnamed.Model->Parts.size() == 1);
	CHECK(Unnamed.Model->Nodes[0].Name.empty());
	CHECK(Unnamed.Model->Parts[0].Name == "Node");

	CHECK(ImportModel("v 0 0 0\n", "Empty.obj").Error == "'Empty.obj' has no triangles to draw");
	CHECK(ImportModel(QuadObj, "Quad.txt").Error ==
		  "'Quad.txt' is not a model file: meshes load from .fbx and .obj files");
}

TEST_CASE("Materials bring every map, and imported meshes have tangents for normal maps")
{
	const FModelFileReader ReadFile = [](std::string_view Path) -> std::optional<std::vector<uint8>>
	{ return Path == "Glow.mtl" ? std::optional(std::vector<uint8>(GlowMtl.begin(), GlowMtl.end())) : std::nullopt; };
	const FModelImportResult Result = ImportModel(GlowObj, "Glow.obj", ReadFile);
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	CHECK(Result.Warnings.empty());
	REQUIRE(Result.Model->Materials.size() == 1);
	const FModelMaterial& Glow = Result.Model->Materials[0];
	// An OBJ's values multiply its textures; without a value, the texture alone counts.
	CHECK(Glow.BaseColor == glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));
	CHECK(Glow.BaseColorTexture.File == "Glow.png");
	CHECK(Glow.Metallic == 0.5f);
	CHECK(Glow.MetallicTexture.File == "Maps/Metal.png");
	CHECK(Glow.Roughness == 1.0f);
	CHECK(Glow.RoughnessTexture.File == "Maps/Rough.png");
	// Images of their own are read from red.
	CHECK(Glow.MetallicChannel == ETextureChannel::Red);
	CHECK(Glow.RoughnessChannel == ETextureChannel::Red);
	CHECK(Glow.NormalTexture.File == "Maps/Bumps.png");
	CHECK_FALSE(Glow.OcclusionTexture.IsSet());
	// Brighter than white: the colour keeps its hue and the intensity its strength.
	CHECK(Near(glm::vec4(Glow.EmissiveColor, Glow.EmissiveIntensity), glm::vec4(1.0f, 0.5f, 0.0f, 2.0f)));
	CHECK(Glow.EmissiveTexture.File == "Glow.png");

	// U grows along +X and the texture's top row is at +Y, so the tangent is +X and right handed.
	const FMeshData& Sign = Result.Model->Parts[0].Mesh;
	REQUIRE(Sign.Vertices.size() == 4);
	for (const FVertex& Vertex : Sign.Vertices)
	{
		CHECK(Vertex.Tangent == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	}
	const FMeshImportResult Merged =
		ImportMeshFromMemory(reinterpret_cast<const uint8*>(GlowObj.data()), GlowObj.size(), "Glow.obj");
	REQUIRE(Merged.Mesh.has_value());
	CHECK(Merged.Mesh->Vertices[0].Tangent == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
}

TEST_CASE("One image used for several maps is read from the channels glTF textures have them in")
{
	constexpr const char* Metalness = "3dsMax|main|metalnessMap";
	constexpr const char* Roughness = "3dsMax|main|roughnessMap";
	constexpr const char* Occlusion = "3dsMax|main|ambientOcclusionMap";
	const auto ImportPaint = [](const std::vector<FTestFbxTexture>& Textures)
	{
		const FModelImportResult Result = ImportModel(MakeTexturedFbx(Textures, ETestFbxMaterial::Gltf), "Board.fbx");
		REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
		REQUIRE(Result.Model->Materials.size() == 1);
		const FModelMaterial Paint = Result.Model->Materials[0];
		REQUIRE(Paint.MetallicTexture.IsSet());
		REQUIRE(Paint.RoughnessTexture.IsSet());
		REQUIRE(Paint.OcclusionTexture.IsSet());
		return Paint;
	};

	const FModelMaterial Packed = ImportPaint(
		{{Metalness, "M", "ORM.png", {}}, {Roughness, "R", "ORM.png", {}}, {Occlusion, "O", "ORM.png", {}}});
	CHECK(Packed.MetallicTexture.File == "ORM.png");
	CHECK(Packed.MetallicChannel == ETextureChannel::Blue);
	CHECK(Packed.RoughnessChannel == ETextureChannel::Green);
	CHECK(Packed.OcclusionChannel == ETextureChannel::Red);

	// Occlusion in an image of its own, as glTF exporters also write it.
	const FModelMaterial Pair =
		ImportPaint({{Metalness, "M", "MR.png", {}}, {Roughness, "R", "MR.png", {}}, {Occlusion, "O", "AO.png", {}}});
	CHECK(Pair.MetallicChannel == ETextureChannel::Blue);
	CHECK(Pair.RoughnessChannel == ETextureChannel::Green);
	CHECK(Pair.OcclusionChannel == ETextureChannel::Red);

	// Sharing with occlusion alone says where that map is, and nothing about the third.
	const FModelMaterial WithMetal =
		ImportPaint({{Metalness, "M", "OM.png", {}}, {Roughness, "R", "R.png", {}}, {Occlusion, "O", "OM.png", {}}});
	CHECK(WithMetal.MetallicChannel == ETextureChannel::Blue);
	CHECK(WithMetal.RoughnessChannel == ETextureChannel::Red);
	const FModelMaterial WithRoughness =
		ImportPaint({{Metalness, "M", "M.png", {}}, {Roughness, "R", "OR.png", {}}, {Occlusion, "O", "OR.png", {}}});
	CHECK(WithRoughness.MetallicChannel == ETextureChannel::Red);
	CHECK(WithRoughness.RoughnessChannel == ETextureChannel::Green);

	// Equal images inside the model are one image, whatever files they were made from; different ones are not, even
	// when the files have the same name.
	const std::vector<uint8> Image = {'o', 'r', 'm'};
	const FModelMaterial Embedded = ImportPaint(
		{{Metalness, "M", "A.png", Image}, {Roughness, "R", "B.png", Image}, {Occlusion, "O", "B.png", {'a', 'o'}}});
	CHECK(Embedded.MetallicTexture.Embedded == Embedded.RoughnessTexture.Embedded);
	CHECK(Embedded.OcclusionTexture.Embedded != Embedded.RoughnessTexture.Embedded);
	CHECK(Embedded.MetallicChannel == ETextureChannel::Blue);
	CHECK(Embedded.RoughnessChannel == ETextureChannel::Green);
}

TEST_CASE("An OBJ's opacity makes a see-through material, and an opacity map in the base colour's alpha a cutout")
{
	const auto ImportLeaf = [](const std::string& Mtl)
	{
		const FModelFileReader ReadFile = [&Mtl](std::string_view)
		{ return std::vector<uint8>(Mtl.begin(), Mtl.end()); };
		FModelImportResult Result =
			ImportModel("mtllib Leaf.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Leaf\nf 1 2 3\n", "Leaf.obj", ReadFile);
		REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
		REQUIRE(Result.Model->Materials.size() == 1);
		return Result;
	};

	const FModelImportResult Solid = ImportLeaf("newmtl Leaf\nKd 1 1 1\nd 1\n");
	CHECK(Solid.Model->Materials[0].AlphaMode == EAlphaMode::Opaque);
	CHECK(Solid.Model->Materials[0].BaseColor.a == 1.0f);
	CHECK_FALSE(Solid.Model->Materials[0].bDoubleSided);

	const FModelImportResult Glass = ImportLeaf("newmtl Leaf\nKd 1 1 1\nd 0.25\n");
	CHECK(Glass.Model->Materials[0].AlphaMode == EAlphaMode::Blend);
	CHECK(Glass.Model->Materials[0].BaseColor.a == 0.25f);

	const FModelImportResult Cutout = ImportLeaf("newmtl Leaf\nmap_Kd Leaf.png\nmap_d Leaf.png\n");
	CHECK(Cutout.Model->Materials[0].AlphaMode == EAlphaMode::Cutout);
	CHECK(Cutout.Model->Materials[0].BaseColor.a == 1.0f);
	CHECK(Cutout.Warnings.empty());

	// Thinned as a whole too: the alpha varies over the surface without making holes.
	const FModelImportResult Thin = ImportLeaf("newmtl Leaf\nmap_Kd Leaf.png\nd 0.5\nmap_d Leaf.png\n");
	CHECK(Thin.Model->Materials[0].AlphaMode == EAlphaMode::Blend);
	CHECK(Thin.Model->Materials[0].BaseColor.a == 0.5f);

	const FModelImportResult Separate = ImportLeaf("newmtl Leaf\nmap_Kd Leaf.png\nmap_d Holes.png\n");
	CHECK(Separate.Model->Materials[0].AlphaMode == EAlphaMode::Opaque);
	REQUIRE(Separate.Warnings.size() == 1);
	CHECK(Separate.Warnings[0].find("Leaf.obj: material 'Leaf' has an opacity map of its own") == 0);
}

TEST_CASE("An FBX material's opacity is the one it states, or else what its transparent colour and factor come to")
{
	const auto ImportPaint = [](const std::vector<FTestFbxTexture>& Textures,
								std::string_view Properties,
								ETestFbxMaterial Material = ETestFbxMaterial::Phong)
	{
		const FModelImportResult Result = ImportModel(MakeTexturedFbx(Textures, Material, Properties), "Board.fbx");
		REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
		REQUIRE(Result.Model->Materials.size() == 1);
		CHECK(Result.Warnings.empty());
		return Result.Model->Materials[0];
	};
	const std::string White = "\t\t\tP: \"TransparentColor\", \"Color\", \"\", \"A\",1,1,1\n";
	const std::string Black = "\t\t\tP: \"TransparentColor\", \"Color\", \"\", \"A\",0,0,0\n";
	const auto Number = [](const char* Name, const char* Value)
	{ return "\t\t\tP: \"" + std::string(Name) + "\", \"Number\", \"\", \"A\"," + Value + "\n"; };

	CHECK(ImportPaint({}, "").AlphaMode == EAlphaMode::Opaque);
	// As Maya writes a solid material: the factor says nothing without a colour.
	CHECK(ImportPaint({}, Black + Number("TransparencyFactor", "1")).AlphaMode == EAlphaMode::Opaque);
	const FModelMaterial WorkedOut = ImportPaint({}, White + Number("TransparencyFactor", "0.25"));
	CHECK(WorkedOut.AlphaMode == EAlphaMode::Blend);
	CHECK(WorkedOut.BaseColor.a == doctest::Approx(0.75f));
	const FModelMaterial Stated =
		ImportPaint({}, Black + Number("TransparencyFactor", "0.6") + Number("Opacity", "0.4"));
	CHECK(Stated.AlphaMode == EAlphaMode::Blend);
	CHECK(Stated.BaseColor.a == doctest::Approx(0.4f));

	// The map is connected to the factor or to the colour, and replaces the value.
	for (const char* Property : {"TransparencyFactor", "TransparentColor"})
	{
		CAPTURE(Property);
		const FModelMaterial Leaf =
			ImportPaint({{"DiffuseColor", "Leaf", "Leaf.png", {}}, {Property, "Leaf", "Leaf.png", {}}}, White);
		CHECK(Leaf.AlphaMode == EAlphaMode::Cutout);
		CHECK(Leaf.BaseColor.a == 1.0f);
	}

	const FModelMaterial Gltf =
		ImportPaint({}, "\t\t\tP: \"3dsMax|main|DoubleSided\", \"Bool\", \"\", \"A\",1\n", ETestFbxMaterial::Gltf);
	CHECK(Gltf.bDoubleSided);
}

TEST_CASE("An FBX texture replaces the value it is connected to")
{
	const FModelImportResult Result = ImportModel(TexturedFbx, "Shield.fbx");
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	REQUIRE(Result.Model->Materials.size() == 1);
	const FModelMaterial& Paint = Result.Model->Materials[0];
	CHECK(Paint.Name == "Paint");
	CHECK(Paint.BaseColorTexture.File == "Textures/Wood.png");
	CHECK(Paint.BaseColor == glm::vec4(1.0f));
	CHECK(Paint.NormalTexture.File == "Textures/Bumps.png");
	CHECK_FALSE(Paint.MetallicTexture.IsSet());
	CHECK(Near(glm::vec4(Paint.EmissiveColor, Paint.EmissiveIntensity), glm::vec4(1.0f, 0.5f, 0.0f, 3.0f)));
	CHECK_FALSE(Paint.EmissiveTexture.IsSet());
}

TEST_CASE("Images inside an FBX file come with the model, named after their files and listed once")
{
	const std::vector<uint8> Wood = {'w', 'o', 'o', 'd'};
	const std::vector<uint8> OtherWood = {'o', 'a', 'k'};
	const std::vector<uint8> Glow = {'g', 'l', 'o', 'w', '!'};
	const std::string Fbx = MakeTexturedFbx({{"DiffuseColor", "Wood", "Board.fbm\\Wood.png", Wood},
											 {"NormalMap", "Bumps", "Board.fbm\\Bumps.png", {}},
											 {"SpecularColor", "Oak", "Other\\Wood.png", OtherWood},
											 {"EmissiveColor", "Glow #1", "", Glow},
											 {"AmbientColor", "Copy", "Copy.png", Wood}});
	const FModelImportResult Result = ImportModel(Fbx, "Board.fbx");
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	CHECK(Result.Warnings.empty());

	// Images no material map of the engine's shows (the specular colour's) are listed too, so names stay the same.
	const FModelData& Model = *Result.Model;
	REQUIRE(Model.Textures.size() == 3);
	CHECK(Model.Textures[0].Name == "Wood.png");
	CHECK(Model.Textures[0].Data == Wood);
	CHECK(Model.Textures[1].Name == "Wood.png (2)");
	CHECK(Model.Textures[1].Data == OtherWood);
	// Without a file name, the texture's own name.
	CHECK(Model.Textures[2].Name == "Glow #1");
	CHECK(Model.Textures[2].Data == Glow);
	CHECK(Model.FindTexture("Wood.png (2)") == &Model.Textures[1]);
	CHECK(Model.FindTexture("Bumps.png") == nullptr);

	REQUIRE(Model.Materials.size() == 1);
	const FModelMaterial& Paint = Model.Materials[0];
	CHECK(Paint.BaseColorTexture.File == "Board.fbm/Wood.png");
	CHECK(Paint.BaseColorTexture.Embedded == 0);
	CHECK(Paint.BaseColor == glm::vec4(1.0f));
	CHECK(Paint.NormalTexture.File == "Board.fbm/Bumps.png");
	CHECK(Paint.NormalTexture.Embedded == -1);
	// An image without a file name is a texture like any other, so it replaces the value too.
	CHECK(Paint.EmissiveTexture.File.empty());
	CHECK(Paint.EmissiveTexture.Embedded == 2);
	CHECK(Paint.EmissiveTexture.IsSet());
	CHECK(Paint.EmissiveColor == glm::vec3(1.0f));
	CHECK_FALSE(Paint.OcclusionTexture.IsSet());

	// Reading the file as one mesh leaves the images alone.
	CHECK(ImportMeshFromMemory(reinterpret_cast<const uint8*>(Fbx.data()), Fbx.size(), "Board.fbx").Mesh.has_value());
}

TEST_CASE("An FBX file whose embedded image is damaged still imports, with a warning")
{
	const std::vector<uint8> Wood = {'w', 'o', 'o', 'd', 'e', 'n'};
	std::string Fbx = MakeTexturedFbx({{"DiffuseColor", "Wood", "Wood.png", Wood}});
	const std::string Encoded = EncodeBase64(Wood);
	const size_t Start = Fbx.find(Encoded);
	REQUIRE(Start != std::string::npos);
	Fbx[Start + 1] = '*';

	const FModelImportResult Result = ImportModel(Fbx, "Board.fbx");
	REQUIRE_MESSAGE(Result.Model.has_value(), Result.Error);
	REQUIRE(Result.Warnings.size() == 1);
	CHECK(Result.Warnings[0].find("Board.fbx: ") == 0);
	CHECK(Result.Warnings[0].find("base64") != std::string::npos);
	CHECK(Result.Model->Parts.size() == 1);
	CHECK(Result.Model->Materials[0].BaseColorTexture.File == "Wood.png");
	CHECK(Result.Model->Materials[0].BaseColorTexture.Embedded == -1);
	CHECK(Result.Model->Textures.empty());
}
