#include "Core/MeshImport.h"

#include "Core/PathUtf8.h"

#include <ufbx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <unordered_set>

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

struct FSceneDeleter
{
	void operator()(ufbx_scene* Scene) const { ufbx_free_scene(Scene); }
};
using FScenePtr = std::unique_ptr<ufbx_scene, FSceneDeleter>;

/** What an import left out. */
struct FSkipped
{
	size_t Faces = 0;
	size_t Triangles = 0;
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

/**
 * Loads a model with the engine's settings: metres, +Y up, the conversion applied to the geometry and the transforms
 * (so no node carries it), and FBX's unusual scale inheritance turned into ordinary transforms. Images inside the
 * file are only read with bTextures.
 */
FScenePtr LoadScene(const uint8* Data,
					size_t Size,
					std::string_view FileName,
					const std::vector<uint8>* MaterialLibrary,
					bool bTextures,
					std::string& OutError)
{
	const std::string Name(FileName);
	ufbx_load_opts Options{};
	Options.file_format = GetFileFormat(FileName);
	if (Options.file_format == UFBX_FILE_FORMAT_UNKNOWN)
	{
		OutError = "'" + Name + "' is not a model file: meshes load from .fbx and .obj files";
		return nullptr;
	}
	Options.no_format_from_content = true;
	Options.no_format_from_extension = true;
	Options.ignore_animation = true;
	Options.ignore_embedded = !bTextures;
	Options.load_external_files = false;
	Options.generate_missing_normals = true;
	Options.target_axes = ufbx_axes_right_handed_y_up;
	Options.target_unit_meters = 1.0;
	Options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
	Options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
	Options.obj_axes = ufbx_axes_right_handed_y_up;
	Options.obj_unit_meters = 1.0;
	if (MaterialLibrary != nullptr)
	{
		Options.obj_mtl_data.data = MaterialLibrary->data();
		Options.obj_mtl_data.size = MaterialLibrary->size();
	}

	ufbx_error Error{};
	FScenePtr Scene(ufbx_load_memory(Data, Size, &Options, &Error));
	if (!Scene)
	{
		OutError = "Cannot read '" + Name + "': " + ToString(Error.description);
		if (Error.info_length > 0)
		{
			OutError += " (" + std::string(Error.info, Error.info_length) + ")";
		}
	}
	return Scene;
}

void AddSceneWarnings(const ufbx_scene& Scene, const std::string& Name, std::vector<std::string>& OutWarnings)
{
	for (size_t Index = 0; Index < Scene.metadata.warnings.count; ++Index)
	{
		const ufbx_warning& Warning = Scene.metadata.warnings.data[Index];
		std::string Text = Name + ": " + ToString(Warning.description);
		if (Warning.count > 1)
		{
			Text += " (" + std::to_string(Warning.count) + " times)";
		}
		OutWarnings.push_back(std::move(Text));
	}
}

void AddSkippedWarnings(const FSkipped& Skipped, const std::string& Name, std::vector<std::string>& OutWarnings)
{
	if (Skipped.Faces > 0)
	{
		OutWarnings.push_back(Name + ": skipped " + std::to_string(Skipped.Faces) +
							  " points and lines (faces with fewer than three corners)");
	}
	if (Skipped.Triangles > 0)
	{
		OutWarnings.push_back(Name + ": skipped " + std::to_string(Skipped.Triangles) +
							  " triangles with positions that are not finite numbers");
	}
}

/**
 * Adds a mesh's faces (all of them, or the listed ones), placed by Transform, counting the faces and triangles it
 * leaves out.
 */
void AddFaces(const ufbx_mesh& Mesh,
			  const ufbx_matrix& Transform,
			  const ufbx_uint32_list* FaceIndices,
			  FMeshBuilder& Builder,
			  FSkipped& OutSkipped)
{
	const ufbx_matrix ForNormals = ufbx_matrix_for_normals(&Transform);
	// A mirroring transform turns the faces inside out: their corners go the other way round to keep them outward.
	const bool bMirrored = ufbx_matrix_determinant(&Transform) < 0.0;

	std::vector<uint32> Corners(Mesh.max_face_triangles * 3);
	const size_t NumFaces = FaceIndices != nullptr ? FaceIndices->count : Mesh.faces.count;
	for (size_t Listed = 0; Listed < NumFaces; ++Listed)
	{
		const ufbx_face Face = Mesh.faces.data[FaceIndices != nullptr ? FaceIndices->data[Listed] : Listed];
		if (Face.num_indices < 3)
		{
			++OutSkipped.Faces;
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
					ToVec3(ufbx_transform_position(&Transform, ufbx_get_vertex_vec3(&Mesh.vertex_position, Index)));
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
				++OutSkipped.Triangles;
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

float ToUnit(ufbx_real Value, float Default)
{
	return std::isfinite(Value) ? std::clamp(static_cast<float>(Value), 0.0f, 1.0f) : Default;
}

/** Adds a name to Names and returns it, with " (2)", " (3)" and so on when it is taken. */
std::string AddUniqueName(const std::string& Name, std::unordered_set<std::string>& Names)
{
	std::string Unique = Name;
	for (int32 Repeat = 2; !Names.insert(Unique).second; ++Repeat)
	{
		Unique = Name + " (" + std::to_string(Repeat) + ")";
	}
	return Unique;
}

/** A texture's file as the model names it (forward slashes), or empty when it names none. */
std::string GetTextureFile(const ufbx_texture& Texture)
{
	std::string File = ToString(Texture.relative_filename.length > 0 ? Texture.relative_filename : Texture.filename);
	std::replace(File.begin(), File.end(), '\\', '/');
	return File;
}

/** Indices in FModelData::Textures by the texture whose image the file carries. */
using FEmbeddedTextures = std::unordered_map<const ufbx_texture*, int32>;

/** Adds the images the file carries to the model, each once however many textures show it. */
FEmbeddedTextures AddTextures(const ufbx_scene& Scene, FModelData& OutModel)
{
	FEmbeddedTextures Indices;
	std::unordered_set<std::string> Names;
	for (size_t Index = 0; Index < Scene.textures.count; ++Index)
	{
		const ufbx_texture& Texture = *Scene.textures.data[Index];
		if (Texture.content.size == 0)
		{
			continue;
		}
		const uint8* Data = static_cast<const uint8*>(Texture.content.data);
		const uint8* End = Data + Texture.content.size;
		const auto Same = std::find_if(OutModel.Textures.begin(),
									   OutModel.Textures.end(),
									   [Data, End](const FModelTexture& Added)
									   { return std::equal(Added.Data.begin(), Added.Data.end(), Data, End); });
		Indices.emplace(&Texture, static_cast<int32>(Same - OutModel.Textures.begin()));
		if (Same != OutModel.Textures.end())
		{
			continue;
		}
		const std::string File = GetTextureFile(Texture);
		std::string Name = File.substr(File.find_last_of('/') + 1);
		if (Name.empty())
		{
			Name = Texture.name.length > 0 ? ToString(Texture.name) : std::string("Texture");
		}
		OutModel.Textures.push_back({AddUniqueName(Name, Names), std::vector<uint8>(Data, End)});
	}
	return Indices;
}

FModelTextureSource GetTextureSource(const ufbx_material_map& Map, const FEmbeddedTextures& Embedded)
{
	FModelTextureSource Source;
	if (Map.texture != nullptr && Map.texture_enabled)
	{
		Source.File = GetTextureFile(*Map.texture);
		const auto Found = Embedded.find(Map.texture);
		Source.Embedded = Found != Embedded.end() ? Found->second : -1;
	}
	return Source;
}

/** True when both are set and show the same image. */
bool IsSameImage(const FModelTextureSource& A, const FModelTextureSource& B)
{
	return A.IsSet() && A.Embedded == B.Embedded && (A.Embedded >= 0 || A.File == B.File);
}

/**
 * A map's value, as a factor its texture multiplies. A texture replaces an FBX value (FBX files keep the value from
 * before the texture was connected), and multiplies an OBJ value (as the MTL format says), or 1 if there is none.
 */
float GetMapFactor(const ufbx_material_map& Map, bool bTextured, bool bTexturesReplaceValues, float Default)
{
	if (bTextured && (bTexturesReplaceValues || !Map.has_value))
	{
		return 1.0f;
	}
	return Map.has_value ? ToUnit(Map.value_real, Default) : Default;
}

/** A material's opacity: 0 is invisible and 1 solid. */
struct FModelOpacity
{
	float Value = 1.0f;
	FModelTextureSource Texture;
};

FModelOpacity GetOpacity(const ufbx_material& Material, const FEmbeddedTextures& Embedded, bool bTexturesReplaceValues)
{
	FModelOpacity Result;
	if (Material.shader_type != UFBX_SHADER_FBX_LAMBERT && Material.shader_type != UFBX_SHADER_FBX_PHONG)
	{
		Result.Texture = GetTextureSource(Material.pbr.opacity, Embedded);
		Result.Value = GetMapFactor(Material.pbr.opacity, Result.Texture.IsSet(), bTexturesReplaceValues, 1.0f);
		return Result;
	}

	// FBX's own materials have a transparent colour and a factor, which programs fill in differently (the factor is
	// the transparency in Blender's files and always 1 in Maya's), and maps are connected to either. But both, and
	// the FBX SDK, also write the opacity they mean; without it, it is what the SDK works out from the other two.
	const ufbx_material_map& Color = Material.fbx.transparency_color;
	const ufbx_material_map& Factor = Material.fbx.transparency_factor;
	Result.Texture = GetTextureSource(Factor, Embedded);
	if (!Result.Texture.IsSet())
	{
		Result.Texture = GetTextureSource(Color, Embedded);
	}
	if (Result.Texture.IsSet() && bTexturesReplaceValues)
	{
		return Result;
	}
	ufbx_real Transparency = 0.0;
	if (Color.has_value)
	{
		const ufbx_vec3& Value = Color.value_vec3;
		Transparency = (Value.x + Value.y + Value.z) / 3.0 * (Factor.has_value ? Factor.value_real : 1.0);
	}
	Result.Value = ToUnit(ufbx_find_real(&Material.props, "Opacity", 1.0 - Transparency), 1.0f);
	return Result;
}

FModelMaterial ToModelMaterial(const ufbx_material& Material,
							   const FEmbeddedTextures& Embedded,
							   bool bTexturesReplaceValues,
							   const std::string& FileName,
							   std::vector<std::string>& OutWarnings)
{
	FModelMaterial Result;
	Result.Name = ToString(Material.name);
	const ufbx_material_pbr_maps& Pbr = Material.pbr;
	Result.BaseColorTexture = GetTextureSource(Pbr.base_color, Embedded);
	if (Pbr.base_color.has_value)
	{
		const ufbx_vec4& Color = Pbr.base_color.value_vec4;
		const float Factor = Pbr.base_factor.has_value ? ToUnit(Pbr.base_factor.value_real, 1.0f) : 1.0f;
		Result.BaseColor = glm::vec4(ToUnit(Color.x, 1.0f) * Factor,
									 ToUnit(Color.y, 1.0f) * Factor,
									 ToUnit(Color.z, 1.0f) * Factor,
									 Pbr.base_color.value_components >= 4 ? ToUnit(Color.w, 1.0f) : 1.0f);
		if (Result.BaseColorTexture.IsSet() && bTexturesReplaceValues)
		{
			Result.BaseColor = glm::vec4(glm::vec3(1.0f), Result.BaseColor.a);
		}
	}
	const FModelOpacity Opacity = GetOpacity(Material, Embedded, bTexturesReplaceValues);
	Result.BaseColor.a *= Opacity.Value;
	const bool bAlphaInBaseColor = IsSameImage(Opacity.Texture, Result.BaseColorTexture);
	if (Opacity.Texture.IsSet() && !bAlphaInBaseColor)
	{
		OutWarnings.push_back(FileName + ": material '" + Result.Name +
							  "' has an opacity map of its own, which is not read (meshes take opacity from the base "
							  "colour texture's alpha)");
	}
	if (Result.BaseColor.a < 1.0f)
	{
		Result.AlphaMode = EAlphaMode::Blend;
	}
	else if (bAlphaInBaseColor)
	{
		// Files do not say whether the map makes holes or thins the surface. Most make holes (leaves, hair, fences),
		// and cutouts are drawn right in any order.
		Result.AlphaMode = EAlphaMode::Cutout;
	}
	Result.bDoubleSided = Material.features.double_sided.enabled;

	Result.MetallicTexture = GetTextureSource(Pbr.metalness, Embedded);
	Result.Metallic = GetMapFactor(Pbr.metalness, Result.MetallicTexture.IsSet(), bTexturesReplaceValues, 0.0f);
	if (Material.features.roughness_as_glossiness.enabled)
	{
		// The file stores glossiness; ufbx turns its value into roughness, but a texture of it cannot be.
		if (GetTextureSource(Pbr.roughness, Embedded).IsSet() || GetTextureSource(Pbr.glossiness, Embedded).IsSet())
		{
			OutWarnings.push_back(FileName + ": material '" + Result.Name +
								  "' has a glossiness map, which is not read (meshes take roughness maps)");
		}
		Result.Roughness = Pbr.roughness.has_value ? ToUnit(Pbr.roughness.value_real, 1.0f) : 1.0f;
	}
	else
	{
		Result.RoughnessTexture = GetTextureSource(Pbr.roughness, Embedded);
		Result.Roughness = GetMapFactor(Pbr.roughness, Result.RoughnessTexture.IsSet(), bTexturesReplaceValues, 1.0f);
	}
	Result.NormalTexture = GetTextureSource(Pbr.normal_map, Embedded);
	Result.OcclusionTexture = GetTextureSource(Pbr.ambient_occlusion, Embedded);
	const bool bMetallicRoughness = IsSameImage(Result.MetallicTexture, Result.RoughnessTexture);
	if (bMetallicRoughness || IsSameImage(Result.MetallicTexture, Result.OcclusionTexture))
	{
		Result.MetallicChannel = ETextureChannel::Blue;
	}
	if (bMetallicRoughness || IsSameImage(Result.RoughnessTexture, Result.OcclusionTexture))
	{
		Result.RoughnessChannel = ETextureChannel::Green;
	}

	Result.EmissiveTexture = GetTextureSource(Pbr.emission_color, Embedded);
	glm::vec3 Emissive(0.0f);
	if (Result.EmissiveTexture.IsSet() && (bTexturesReplaceValues || !Pbr.emission_color.has_value))
	{
		Emissive = glm::vec3(1.0f);
	}
	else if (Pbr.emission_color.has_value)
	{
		const ufbx_vec4& Color = Pbr.emission_color.value_vec4;
		Emissive = glm::vec3(static_cast<float>(Color.x), static_cast<float>(Color.y), static_cast<float>(Color.z));
	}
	float Intensity = 1.0f;
	if (Pbr.emission_factor.has_value && std::isfinite(Pbr.emission_factor.value_real))
	{
		Intensity = std::max(static_cast<float>(Pbr.emission_factor.value_real), 0.0f);
	}
	if (!IsFinite(Emissive))
	{
		Emissive = glm::vec3(0.0f);
	}
	Emissive = glm::max(Emissive, glm::vec3(0.0f));
	// The colour stays a colour (0 to 1); anything brighter goes into the intensity.
	const float Brightest = std::max({Emissive.r, Emissive.g, Emissive.b});
	if (Brightest > 1.0f)
	{
		Emissive /= Brightest;
		Intensity *= Brightest;
	}
	Result.EmissiveColor = Emissive;
	Result.EmissiveIntensity = Emissive == glm::vec3(0.0f) ? 1.0f : Intensity;
	return Result;
}

/** The file an OBJ names on its first "mtllib" line, or empty. */
std::string FindMaterialLibrary(const uint8* Data, size_t Size)
{
	const std::string_view Text(reinterpret_cast<const char*>(Data), Size);
	size_t Start = 0;
	while (Start < Text.size())
	{
		size_t End = Text.find('\n', Start);
		if (End == std::string_view::npos)
		{
			End = Text.size();
		}
		std::string_view Line = Text.substr(Start, End - Start);
		Start = End + 1;
		while (!Line.empty() && (Line.front() == ' ' || Line.front() == '\t'))
		{
			Line.remove_prefix(1);
		}
		if (Line.substr(0, 7) != "mtllib " && Line.substr(0, 7) != "mtllib\t")
		{
			continue;
		}
		Line.remove_prefix(7);
		while (!Line.empty() && (Line.front() == ' ' || Line.front() == '\t'))
		{
			Line.remove_prefix(1);
		}
		while (!Line.empty() && (Line.back() == ' ' || Line.back() == '\t' || Line.back() == '\r'))
		{
			Line.remove_suffix(1);
		}
		std::string Name(Line);
		std::replace(Name.begin(), Name.end(), '\\', '/');
		return Name;
	}
	return std::string();
}

/** Visits a node's subtree, parents first, adding the nodes and the parts drawn at them. */
class FModelBuilder
{
public:
	FModelBuilder(FModelData& InModel,
				  FSkipped& InSkipped,
				  const FEmbeddedTextures& InEmbedded,
				  bool bInTexturesReplaceValues,
				  const std::string& InFileName,
				  std::vector<std::string>& InWarnings)
		: Model(InModel), Skipped(InSkipped), Embedded(InEmbedded), bTexturesReplaceValues(bInTexturesReplaceValues),
		  FileName(InFileName), Warnings(InWarnings)
	{
	}

	void AddNode(const ufbx_node& Node, int32 Parent)
	{
		FModelNode Added;
		Added.Name = ToString(Node.name);
		Added.Parent = Parent;
		// The transform relative to the parent node (at the top, to the file's root, which the conversion to metres
		// and +Y up leaves as it is).
		const ufbx_transform Transform =
			ufbx_matrix_to_transform(Parent < 0 ? &Node.node_to_world : &Node.node_to_parent);
		Added.Position = ToVec3(Transform.translation);
		Added.Rotation = glm::normalize(glm::quat(static_cast<float>(Transform.rotation.w),
												  static_cast<float>(Transform.rotation.x),
												  static_cast<float>(Transform.rotation.y),
												  static_cast<float>(Transform.rotation.z)));
		Added.Scale = ToVec3(Transform.scale);
		const int32 Index = static_cast<int32>(Model.Nodes.size());
		Model.Nodes.push_back(Added);

		if (Node.mesh != nullptr)
		{
			AddParts(Node, Index);
		}
		for (size_t Child = 0; Child < Node.children.count; ++Child)
		{
			AddNode(*Node.children.data[Child], Index);
		}
	}

private:
	void AddParts(const ufbx_node& Node, int32 NodeIndex)
	{
		const ufbx_mesh& Mesh = *Node.mesh;
		const std::string NodeName = Model.Nodes[static_cast<size_t>(NodeIndex)].Name.empty()
										 ? std::string("Node")
										 : Model.Nodes[static_cast<size_t>(NodeIndex)].Name;
		if (Mesh.material_parts.count <= 1)
		{
			AddPart(Node, NodeIndex, NodeName, 0, nullptr);
			return;
		}
		for (size_t Index = 0; Index < Mesh.material_parts.count; ++Index)
		{
			const ufbx_mesh_part& Part = Mesh.material_parts.data[Index];
			if (Part.num_faces > 0)
			{
				AddPart(Node, NodeIndex, NodeName + "/" + std::to_string(Part.index), Part.index, &Part.face_indices);
			}
		}
	}

	void AddPart(const ufbx_node& Node,
				 int32 NodeIndex,
				 const std::string& BaseName,
				 uint32 Slot,
				 const ufbx_uint32_list* FaceIndices)
	{
		FMeshBuilder Builder;
		AddFaces(*Node.mesh, Node.geometry_to_node, FaceIndices, Builder, Skipped);
		if (Builder.Mesh.Indices.empty())
		{
			return;
		}
		FModelPart Part;
		Part.Name = AddUniqueName(BaseName, Names);
		Part.Node = NodeIndex;
		// The node's own material list can differ from the mesh's when one mesh is shared by several nodes.
		const ufbx_material* Material = Slot < Node.materials.count			? Node.materials.data[Slot]
										: Slot < Node.mesh->materials.count ? Node.mesh->materials.data[Slot]
																			: nullptr;
		if (Material != nullptr)
		{
			const auto [Found, bAdded] =
				MaterialIndices.try_emplace(Material, static_cast<int32>(Model.Materials.size()));
			if (bAdded)
			{
				Model.Materials.push_back(
					ToModelMaterial(*Material, Embedded, bTexturesReplaceValues, FileName, Warnings));
			}
			Part.Material = Found->second;
		}
		Builder.Mesh.ComputeTangents();
		Part.Mesh = std::move(Builder.Mesh);
		Model.Parts.push_back(std::move(Part));
	}

	FModelData& Model;
	FSkipped& Skipped;
	const FEmbeddedTextures& Embedded;
	bool bTexturesReplaceValues;
	const std::string& FileName;
	std::vector<std::string>& Warnings;
	std::unordered_set<std::string> Names;
	std::unordered_map<const ufbx_material*, int32> MaterialIndices;
};
} // namespace

bool IsModelFileName(std::string_view FileName)
{
	return GetFileFormat(FileName) != UFBX_FILE_FORMAT_UNKNOWN;
}

FMeshImportResult ImportMeshFromMemory(const uint8* Data, size_t Size, std::string_view FileName)
{
	FMeshImportResult Result;
	const std::string Name(FileName);
	const FScenePtr Scene = LoadScene(Data, Size, FileName, nullptr, /*bTextures*/ false, Result.Error);
	if (!Scene)
	{
		return Result;
	}
	AddSceneWarnings(*Scene, Name, Result.Warnings);

	FMeshBuilder Builder;
	FSkipped Skipped;
	for (size_t Index = 0; Index < Scene->nodes.count; ++Index)
	{
		const ufbx_node* Node = Scene->nodes.data[Index];
		if (Node->mesh != nullptr)
		{
			AddFaces(*Node->mesh, Node->geometry_to_world, nullptr, Builder, Skipped);
		}
	}
	AddSkippedWarnings(Skipped, Name, Result.Warnings);
	if (Builder.Mesh.Indices.empty())
	{
		Result.Error = "'" + Name + "' has no triangles to draw";
		return Result;
	}
	Builder.Mesh.ComputeTangents();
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

const FModelPart* FModelData::FindPart(std::string_view Name) const
{
	const auto Found =
		std::find_if(Parts.begin(), Parts.end(), [Name](const FModelPart& Part) { return Part.Name == Name; });
	return Found != Parts.end() ? &*Found : nullptr;
}

const FModelTexture* FModelData::FindTexture(std::string_view Name) const
{
	const auto Found = std::find_if(
		Textures.begin(), Textures.end(), [Name](const FModelTexture& Texture) { return Texture.Name == Name; });
	return Found != Textures.end() ? &*Found : nullptr;
}

FModelImportResult
ImportModelFromMemory(const uint8* Data, size_t Size, std::string_view FileName, const FModelFileReader& ReadFile)
{
	FModelImportResult Result;
	const std::string Name(FileName);

	std::optional<std::vector<uint8>> MaterialLibrary;
	if (ReadFile && GetFileFormat(FileName) == UFBX_FILE_FORMAT_OBJ)
	{
		const std::string Named = FindMaterialLibrary(Data, Size);
		if (!Named.empty())
		{
			MaterialLibrary = ReadFile(Named);
		}
		if (!MaterialLibrary)
		{
			const std::string_view Base = FileName.substr(FileName.find_last_of("/\\") + 1);
			MaterialLibrary = ReadFile(std::string(Base.substr(0, Base.find_last_of('.'))) + ".mtl");
		}
		if (!MaterialLibrary && !Named.empty())
		{
			Result.Warnings.push_back(Name + ": cannot read its material library '" + Named + "'");
		}
	}

	const FScenePtr Scene = LoadScene(
		Data, Size, FileName, MaterialLibrary ? &*MaterialLibrary : nullptr, /*bTextures*/ true, Result.Error);
	if (!Scene)
	{
		return Result;
	}
	AddSceneWarnings(*Scene, Name, Result.Warnings);

	FModelData Model;
	FSkipped Skipped;
	const FEmbeddedTextures Embedded = AddTextures(*Scene, Model);
	const bool bTexturesReplaceValues = Scene->metadata.file_format == UFBX_FILE_FORMAT_FBX;
	FModelBuilder Builder(Model, Skipped, Embedded, bTexturesReplaceValues, Name, Result.Warnings);
	const ufbx_node& Root = *Scene->root_node;
	for (size_t Child = 0; Child < Root.children.count; ++Child)
	{
		Builder.AddNode(*Root.children.data[Child], -1);
	}
	AddSkippedWarnings(Skipped, Name, Result.Warnings);
	if (Model.Parts.empty())
	{
		Result.Error = "'" + Name + "' has no triangles to draw";
		return Result;
	}
	Result.Model = std::move(Model);
	return Result;
}
