#include "Core/MeshData.h"

#include <algorithm>
#include <cmath>

bool FMeshData::IsValid() const
{
	if (Vertices.empty() || Indices.empty() || Indices.size() % 3 != 0)
	{
		return false;
	}
	return std::all_of(Indices.begin(), Indices.end(), [this](uint32 Index) { return Index < Vertices.size(); });
}

FBounds FMeshData::ComputeBounds() const
{
	if (Vertices.empty())
	{
		return FBounds{};
	}
	FBounds Bounds{Vertices[0].Position, Vertices[0].Position};
	for (const FVertex& Vertex : Vertices)
	{
		Bounds.Min = glm::min(Bounds.Min, Vertex.Position);
		Bounds.Max = glm::max(Bounds.Max, Vertex.Position);
	}
	return Bounds;
}

namespace
{
/** Appends a quad centred on Center, spanned by U and V where U x V == Normal (counter-clockwise from outside). */
void AddQuad(FMeshData& Mesh,
			 const glm::vec3& Normal,
			 const glm::vec3& U,
			 const glm::vec3& V,
			 const glm::vec3& Center,
			 float HalfU,
			 float HalfV)
{
	const uint32 First = static_cast<uint32>(Mesh.Vertices.size());
	const glm::vec3 Du = U * HalfU;
	const glm::vec3 Dv = V * HalfV;
	Mesh.Vertices.push_back({Center - Du - Dv, Normal, {0.0f, 1.0f}});
	Mesh.Vertices.push_back({Center + Du - Dv, Normal, {1.0f, 1.0f}});
	Mesh.Vertices.push_back({Center + Du + Dv, Normal, {1.0f, 0.0f}});
	Mesh.Vertices.push_back({Center - Du + Dv, Normal, {0.0f, 0.0f}});
	for (const uint32 Offset : {0u, 1u, 2u, 0u, 2u, 3u})
	{
		Mesh.Indices.push_back(First + Offset);
	}
}
} // namespace

FMeshData FMeshPrimitives::CreateBox(const glm::vec3& Size)
{
	FMeshData Mesh;
	const glm::vec3 Half = Size * 0.5f;
	const glm::vec3 X(1.0f, 0.0f, 0.0f);
	const glm::vec3 Y(0.0f, 1.0f, 0.0f);
	const glm::vec3 Z(0.0f, 0.0f, 1.0f);

	AddQuad(Mesh, X, Y, Z, X * Half.x, Half.y, Half.z);
	AddQuad(Mesh, -X, Z, Y, -X * Half.x, Half.z, Half.y);
	AddQuad(Mesh, Y, Z, X, Y * Half.y, Half.z, Half.x);
	AddQuad(Mesh, -Y, X, Z, -Y * Half.y, Half.x, Half.z);
	AddQuad(Mesh, Z, X, Y, Z * Half.z, Half.x, Half.y);
	AddQuad(Mesh, -Z, Y, X, -Z * Half.z, Half.y, Half.x);
	return Mesh;
}

FMeshData FMeshPrimitives::CreatePlane(float Width, float Depth)
{
	FMeshData Mesh;
	AddQuad(
		Mesh, glm::vec3(0, 1, 0), glm::vec3(0, 0, 1), glm::vec3(1, 0, 0), glm::vec3(0.0f), Depth * 0.5f, Width * 0.5f);
	return Mesh;
}

FMeshData FMeshPrimitives::CreateSphere(float Radius, uint32 Segments, uint32 Rings)
{
	Segments = std::max(Segments, 3u);
	Rings = std::max(Rings, 2u);
	constexpr float Pi = 3.14159265358979323846f;

	FMeshData Mesh;
	for (uint32 Ring = 0; Ring <= Rings; ++Ring)
	{
		const float Theta = Pi * static_cast<float>(Ring) / static_cast<float>(Rings);
		for (uint32 Segment = 0; Segment <= Segments; ++Segment)
		{
			const float Phi = 2.0f * Pi * static_cast<float>(Segment) / static_cast<float>(Segments);
			const glm::vec3 Normal(std::sin(Theta) * std::cos(Phi), std::cos(Theta), std::sin(Theta) * std::sin(Phi));
			Mesh.Vertices.push_back({Normal * Radius,
									 Normal,
									 {static_cast<float>(Segment) / static_cast<float>(Segments),
									  static_cast<float>(Ring) / static_cast<float>(Rings)}});
		}
	}

	const uint32 Stride = Segments + 1;
	for (uint32 Ring = 0; Ring < Rings; ++Ring)
	{
		for (uint32 Segment = 0; Segment < Segments; ++Segment)
		{
			const uint32 A = Ring * Stride + Segment;
			const uint32 B = A + Stride;
			for (const uint32 Index : {A, A + 1, B, A + 1, B + 1, B})
			{
				Mesh.Indices.push_back(Index);
			}
		}
	}
	return Mesh;
}
