#include "Core/MeshImport.h"

#include "Core/PathUtf8.h"

#include <ufbx.h>

#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace
{
/** A vertex's bits, so only exactly equal vertices are shared. */
using FVertexBits = std::array<uint32, sizeof(FVertex) / sizeof(uint32)>;

struct FVertexBitsHash
{
	size_t operator()(const FVertexBits& Bits) const
	{
		size_t Hash = 1469598103934665603ull;
		for (const uint32 Word : Bits)
		{
			Hash = (Hash ^ Word) * 1099511628211ull;
		}
		return Hash;
	}
};

/** Builds one indexed mesh from triangles, sharing equal vertices. */
class FMeshBuilder
{
public:
	void AddTriangle(const FVertex (&Corners)[3])
	{
		for (const FVertex& Corner : Corners)
		{
			FVertexBits Bits;
			std::memcpy(Bits.data(), &Corner, sizeof(FVertex));
			const auto [It, bInserted] = IndexByVertex.try_emplace(Bits, static_cast<uint32>(Mesh.Vertices.size()));
			if (bInserted)
			{
				Mesh.Vertices.push_back(Corner);
			}
			Mesh.Indices.push_back(It->second);
		}
	}

	FMeshData Mesh;

private:
	std::unordered_map<FVertexBits, uint32, FVertexBitsHash> IndexByVertex;
};

glm::vec3 ToVec3(const ufbx_vec3& Value)
{
	return glm::vec3(static_cast<float>(Value.x), static_cast<float>(Value.y), static_cast<float>(Value.z));
}

bool IsFinite(const glm::vec3& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

std::string ToString(const ufbx_string& Text)
{
	return std::string(Text.data, Text.length);
}

/** The file format for a file name's extension, or UFBX_FILE_FORMAT_UNKNOWN. */
ufbx_file_format GetFileFormat(std::string_view FileName)
{
	const size_t Dot = FileName.find_last_of('.');
	if (Dot == std::string_view::npos || FileName.find_first_of("/\\", Dot) != std::string_view::npos)
	{
		return UFBX_FILE_FORMAT_UNKNOWN;
	}
	std::string Extension(FileName.substr(Dot));
	for (char& Character : Extension)
	{
		if (Character >= 'A' && Character <= 'Z')
		{
			Character = static_cast<char>(Character - 'A' + 'a');
		}
	}
	if (Extension == ".fbx")
	{
		return UFBX_FILE_FORMAT_FBX;
	}
	if (Extension == ".obj")
	{
		return UFBX_FILE_FORMAT_OBJ;
	}
	return UFBX_FILE_FORMAT_UNKNOWN;
}

/** Adds one node's mesh, placed in the file's world space, counting the faces and triangles it leaves out. */
void AddNodeMesh(const ufbx_node& Node, FMeshBuilder& Builder, size_t& OutSkippedFaces, size_t& OutBadTriangles)
{
	const ufbx_mesh& Mesh = *Node.mesh;
	const ufbx_matrix& ToWorld = Node.geometry_to_world;
	const ufbx_matrix ForNormals = ufbx_matrix_for_normals(&ToWorld);
	// A mirroring transform turns the faces inside out: their corners go the other way round to keep them outward.
	const bool bMirrored = ufbx_matrix_determinant(&ToWorld) < 0.0;

	std::vector<uint32> Corners(Mesh.max_face_triangles * 3);
	for (size_t FaceIndex = 0; FaceIndex < Mesh.faces.count; ++FaceIndex)
	{
		const ufbx_face Face = Mesh.faces.data[FaceIndex];
		if (Face.num_indices < 3)
		{
			++OutSkippedFaces;
			continue;
		}
		const uint32 NumTriangles = ufbx_triangulate_face(Corners.data(), Corners.size(), &Mesh, Face);
		for (uint32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			FVertex Vertices[3];
			for (uint32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Index = Corners[Triangle * 3 + Corner];
				FVertex& Vertex = Vertices[bMirrored && Corner > 0 ? 3 - Corner : Corner];
				Vertex.Position =
					ToVec3(ufbx_transform_position(&ToWorld, ufbx_get_vertex_vec3(&Mesh.vertex_position, Index)));
				Vertex.Normal = Mesh.vertex_normal.exists
									? ToVec3(ufbx_transform_direction(&ForNormals,
																	  ufbx_get_vertex_vec3(&Mesh.vertex_normal, Index)))
									: glm::vec3(0.0f);
				if (Mesh.vertex_uv.exists)
				{
					const ufbx_vec2 UV = ufbx_get_vertex_vec2(&Mesh.vertex_uv, Index);
					// Model files count texture rows from the bottom; the engine from the top.
					Vertex.UV = glm::vec2(static_cast<float>(UV.x), 1.0f - static_cast<float>(UV.y));
				}
			}
			if (!IsFinite(Vertices[0].Position) || !IsFinite(Vertices[1].Position) || !IsFinite(Vertices[2].Position))
			{
				++OutBadTriangles;
				continue;
			}
			// Normals the file leaves out or gets wrong (zero, not finite) face the way the triangle does.
			const glm::vec3 FaceNormal =
				glm::cross(Vertices[1].Position - Vertices[0].Position, Vertices[2].Position - Vertices[0].Position);
			const float FaceNormalLength = glm::length(FaceNormal);
			for (FVertex& Vertex : Vertices)
			{
				const float Length = glm::length(Vertex.Normal);
				if (std::isfinite(Length) && Length > 1e-20f)
				{
					Vertex.Normal /= Length;
				}
				else if (std::isfinite(FaceNormalLength) && FaceNormalLength > 1e-20f)
				{
					Vertex.Normal = FaceNormal / FaceNormalLength;
				}
				else
				{
					Vertex.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
				}
				if (!std::isfinite(Vertex.UV.x) || !std::isfinite(Vertex.UV.y))
				{
					Vertex.UV = glm::vec2(0.0f);
				}
			}
			Builder.AddTriangle(Vertices);
		}
	}
}
} // namespace

FMeshImportResult ImportMeshFromMemory(const uint8* Data, size_t Size, std::string_view FileName)
{
	FMeshImportResult Result;
	const std::string Name(FileName);
	ufbx_load_opts Options{};
	Options.file_format = GetFileFormat(FileName);
	if (Options.file_format == UFBX_FILE_FORMAT_UNKNOWN)
	{
		Result.Error = "'" + Name + "' is not a model file: meshes load from .fbx and .obj files";
		return Result;
	}
	Options.no_format_from_content = true;
	Options.no_format_from_extension = true;
	Options.ignore_animation = true;
	Options.ignore_embedded = true;
	Options.load_external_files = false;
	Options.generate_missing_normals = true;
	Options.target_axes = ufbx_axes_right_handed_y_up;
	Options.target_unit_meters = 1.0;
	Options.obj_axes = ufbx_axes_right_handed_y_up;
	Options.obj_unit_meters = 1.0;

	ufbx_error Error{};
	ufbx_scene* Scene = ufbx_load_memory(Data, Size, &Options, &Error);
	if (Scene == nullptr)
	{
		Result.Error = "Cannot read '" + Name + "': " + ToString(Error.description);
		if (Error.info_length > 0)
		{
			Result.Error += " (" + std::string(Error.info, Error.info_length) + ")";
		}
		return Result;
	}

	for (size_t Index = 0; Index < Scene->metadata.warnings.count; ++Index)
	{
		const ufbx_warning& Warning = Scene->metadata.warnings.data[Index];
		std::string Text = Name + ": " + ToString(Warning.description);
		if (Warning.count > 1)
		{
			Text += " (" + std::to_string(Warning.count) + " times)";
		}
		Result.Warnings.push_back(std::move(Text));
	}

	FMeshBuilder Builder;
	size_t SkippedFaces = 0;
	size_t BadTriangles = 0;
	for (size_t Index = 0; Index < Scene->nodes.count; ++Index)
	{
		const ufbx_node* Node = Scene->nodes.data[Index];
		if (Node->mesh != nullptr)
		{
			AddNodeMesh(*Node, Builder, SkippedFaces, BadTriangles);
		}
	}
	ufbx_free_scene(Scene);

	if (SkippedFaces > 0)
	{
		Result.Warnings.push_back(Name + ": skipped " + std::to_string(SkippedFaces) +
								  " points and lines (faces with fewer than three corners)");
	}
	if (BadTriangles > 0)
	{
		Result.Warnings.push_back(Name + ": skipped " + std::to_string(BadTriangles) +
								  " triangles with positions that are not finite numbers");
	}
	if (Builder.Mesh.Indices.empty())
	{
		Result.Error = "'" + Name + "' has no triangles to draw";
		return Result;
	}
	Result.Mesh = std::move(Builder.Mesh);
	return Result;
}

FMeshImportResult ImportMeshFromFile(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	std::vector<uint8> Bytes;
	if (Stream)
	{
		Bytes.assign(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
	}
	if (!Stream.is_open() || Stream.bad())
	{
		FMeshImportResult Result;
		Result.Error = "Cannot read " + PathToUtf8(File);
		return Result;
	}
	return ImportMeshFromMemory(Bytes.data(), Bytes.size(), PathToUtf8(File.filename()));
}
