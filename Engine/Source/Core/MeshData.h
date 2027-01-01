#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/** Vertex layout shared by the CPU mesh data and the GPU vertex buffers. */
struct FVertex
{
	glm::vec3 Position{0.0f};
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
	glm::vec2 UV{0.0f};
	/**
	 * xyz: the direction U grows along the surface, perpendicular to Normal. w: +1 or -1, the sign that makes
	 * cross(Normal, xyz) * w point up the texture (toward its top row, where V is 0): the direction a normal map's
	 * green channel points (the OpenGL convention, which Blender and glTF use). Only normal maps read it.
	 */
	glm::vec4 Tangent{1.0f, 0.0f, 0.0f, 1.0f};
};

struct FBounds
{
	glm::vec3 Min{0.0f};
	glm::vec3 Max{0.0f};

	glm::vec3 GetCenter() const { return (Min + Max) * 0.5f; }

	glm::vec3 GetExtent() const { return Max - Min; }

	/** The box around this one moved by a transform. */
	FBounds TransformedBy(const glm::mat4& Transform) const;
};

/** The bones a vertex of a skinned mesh follows, up to four, as indices in FMeshData::SkinBones. */
struct FSkinWeights
{
	std::array<uint16, 4> Bones{0, 0, 0, 0};
	/** How much it follows each: they add up to 1, and bones it does not use have 0. */
	std::array<float, 4> Weights{1.0f, 0.0f, 0.0f, 0.0f};
};

/** A bone that a skinned mesh follows. */
struct FSkinBone
{
	/** The bone's name in the skeleton (FSkeleton): how the two find each other. */
	std::string Name;
	/** From the mesh's space to the bone's, where the mesh was attached to it. */
	glm::mat4 MeshToBone{1.0f};
};

/** A simpler version of a mesh, for when it is far away: other triangles between some of its vertices. */
struct FMeshLevel
{
	std::vector<uint32> Indices;
	/**
	 * How far it is from the mesh itself, in the mesh's space: seen from where that is less than a pixel, it is as
	 * good.
	 */
	float Error = 0.0f;
};

/** CPU side triangle mesh. Counter-clockwise triangles face outward. */
struct FMeshData
{
	std::vector<FVertex> Vertices;
	std::vector<uint32> Indices;
	/** Simpler and simpler versions (AddSimplerLevels), or none. */
	std::vector<FMeshLevel> Levels;
	/**
	 * For a mesh that bends with the bones of a skeleton, the bones each vertex follows, one entry per vertex. Empty
	 * for any other mesh.
	 */
	std::vector<FSkinWeights> SkinWeights;
	std::vector<FSkinBone> SkinBones;

	bool IsSkinned() const { return !SkinWeights.empty(); }

	uint32 GetNumTriangles() const { return static_cast<uint32>(Indices.size() / 3); }

	/**
	 * True when there is geometry, the index count is a multiple of three, and every index is in range, those of the
	 * levels and of a skinned mesh's bones too.
	 */
	bool IsValid() const;

	/** Axis aligned bounds of all vertices. Returns zero bounds for an empty mesh. */
	FBounds ComputeBounds() const;

	/**
	 * Fills every vertex's Tangent from the texture coordinates of the triangles around it, weighted by their angle
	 * at the vertex. Where triangles with mirrored texture coordinates share a vertex, the vertex is split, one copy
	 * for each side, so the mesh can gain vertices, and loses its Levels. Vertices whose triangles have no usable
	 * texture coordinates get some tangent perpendicular to their normal. Does nothing unless the mesh IsValid.
	 */
	void ComputeTangents();
};

/** The shape of a mesh without its looks: what collision is worked out from. */
struct FMeshGeometry
{
	std::vector<glm::vec3> Positions;
	/** Three per triangle, counter-clockwise seen from outside. */
	std::vector<uint32> Indices;
};

/** Where a ray meets a mesh. */
struct FMeshRayHit
{
	/** How many times the ray's Direction it is from its Origin. */
	float Distance = 0.0f;
	/** Of the triangle, outwards; not normalised. */
	glm::vec3 Normal{0.0f};
};

/**
 * The first triangle that a ray meets, all of it in the mesh's space, at most MaxDistance times Direction away from
 * Origin. Triangles are seen from their front only, unless bBothSides. Bounds is the box around the mesh.
 */
std::optional<FMeshRayHit> RaycastMesh(const FMeshGeometry& Geometry,
									   const FBounds& Bounds,
									   const glm::vec3& Origin,
									   const glm::vec3& Direction,
									   float MaxDistance,
									   bool bBothSides);

/** Finds a mesh's geometry by its id (FMeshId), or returns nullptr. The renderer, which owns the meshes, has one. */
using FMeshGeometrySource = std::function<const FMeshGeometry*(uint32 MeshId)>;

/** Procedural mesh generators. All meshes are centred on the origin with outward normals, and have tangents. */
class FMeshPrimitives
{
public:
	/** Box with 24 vertices (hard edges). Size is the full extent along each axis. */
	static FMeshData CreateBox(const glm::vec3& Size);

	/** Single quad in the XZ plane facing +Y. */
	static FMeshData CreatePlane(float Width, float Depth);

	/** UV sphere. Needs at least 3 segments and 2 rings; smaller values are clamped. */
	static FMeshData CreateSphere(float Radius, uint32 Segments = 32, uint32 Rings = 16);
};
