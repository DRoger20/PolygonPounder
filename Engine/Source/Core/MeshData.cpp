#include "Core/MeshData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

FBounds FBounds::TransformedBy(const glm::mat4& Transform) const
{
	FBounds Result{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(std::numeric_limits<float>::lowest())};
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const glm::vec3 Point(
			(Corner & 1) != 0 ? Max.x : Min.x, (Corner & 2) != 0 ? Max.y : Min.y, (Corner & 4) != 0 ? Max.z : Min.z);
		const glm::vec3 Moved(Transform * glm::vec4(Point, 1.0f));
		Result.Min = glm::min(Result.Min, Moved);
		Result.Max = glm::max(Result.Max, Moved);
	}
	return Result;
}

std::optional<FMeshRayHit> RaycastMesh(const FMeshGeometry& Geometry,
									   const FBounds& Bounds,
									   const glm::vec3& Origin,
									   const glm::vec3& Direction,
									   float MaxDistance,
									   bool bBothSides)
{
	// The part of the ray that is between each two sides of the box.
	float Enter = 0.0f;
	float Leave = MaxDistance;
	for (glm::length_t Axis = 0; Axis < 3; ++Axis)
	{
		if (Direction[Axis] == 0.0f)
		{
			if (Origin[Axis] < Bounds.Min[Axis] || Origin[Axis] > Bounds.Max[Axis])
			{
				return std::nullopt;
			}
			continue;
		}
		const float ToMin = (Bounds.Min[Axis] - Origin[Axis]) / Direction[Axis];
		const float ToMax = (Bounds.Max[Axis] - Origin[Axis]) / Direction[Axis];
		Enter = std::max(Enter, std::min(ToMin, ToMax));
		Leave = std::min(Leave, std::max(ToMin, ToMax));
	}
	// A little more room than none: a flat mesh has a box without any, which rounding can miss.
	if (!(Enter <= Leave + std::abs(Leave) * 1e-5f))
	{
		return std::nullopt;
	}

	std::optional<FMeshRayHit> Closest;
	for (size_t Index = 0; Index + 2 < Geometry.Indices.size(); Index += 3)
	{
		const glm::vec3& A = Geometry.Positions[Geometry.Indices[Index]];
		const glm::vec3 AB = Geometry.Positions[Geometry.Indices[Index + 1]] - A;
		const glm::vec3 AC = Geometry.Positions[Geometry.Indices[Index + 2]] - A;
		const glm::vec3 Normal = glm::cross(AB, AC);
		// How much the ray goes into the front.
		const float Facing = -glm::dot(Direction, Normal);
		if (Facing == 0.0f || (Facing < 0.0f && !bBothSides))
		{
			continue;
		}
		const glm::vec3 AO = Origin - A;
		const float Distance = glm::dot(AO, Normal) / Facing;
		const glm::vec3 Across = glm::cross(AO, Direction);
		const float U = glm::dot(AC, Across) / Facing;
		const float V = -glm::dot(AB, Across) / Facing;
		// Written so that NaN fails.
		if (U >= 0.0f && V >= 0.0f && U + V <= 1.0f && Distance >= 0.0f &&
			Distance <= (Closest ? Closest->Distance : MaxDistance))
		{
			Closest = FMeshRayHit{Distance, Facing > 0.0f ? Normal : -Normal};
		}
	}
	return Closest;
}

bool FMeshData::IsValid() const
{
	const auto AreTriangles = [this](const std::vector<uint32>& Corners)
	{
		return !Corners.empty() && Corners.size() % 3 == 0 &&
			   std::all_of(Corners.begin(), Corners.end(), [this](uint32 Index) { return Index < Vertices.size(); });
	};
	if (Vertices.empty() || !AreTriangles(Indices) ||
		!std::all_of(
			Levels.begin(), Levels.end(), [&](const FMeshLevel& Level) { return AreTriangles(Level.Indices); }))
	{
		return false;
	}
	if (IsSkinned() && (SkinWeights.size() != Vertices.size() ||
						!std::all_of(SkinWeights.begin(),
									 SkinWeights.end(),
									 [this](const FSkinWeights& Skin)
									 {
										 return std::all_of(Skin.Bones.begin(),
															Skin.Bones.end(),
															[this](uint16 Bone) { return Bone < SkinBones.size(); });
									 })))
	{
		return false;
	}
	return true;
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
/** Some unit vector perpendicular to a unit Normal. */
glm::vec3 GetAnyPerpendicular(const glm::vec3& Normal)
{
	const glm::vec3 Axis = std::abs(Normal.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
	return glm::normalize(glm::cross(Axis, Normal));
}

glm::vec3 NormalizeOr(const glm::vec3& Value, const glm::vec3& Fallback)
{
	const float Length = glm::length(Value);
	return std::isfinite(Length) && Length > 1e-12f ? Value / Length : Fallback;
}
} // namespace

void FMeshData::ComputeTangents()
{
	if (!IsValid())
	{
		return;
	}

	// They know nothing of the vertices that are added here.
	Levels.clear();

	// Each vertex sums the tangents of its corners on each side: right handed (index 0) and mirrored (index 1).
	struct FSums
	{
		std::array<glm::vec3, 2> Tangent{glm::vec3(0.0f), glm::vec3(0.0f)};
		std::array<float, 2> Weight{0.0f, 0.0f};
	};
	std::vector<FSums> Sums(Vertices.size());
	// The side of each corner, -1 where its triangle has no usable texture coordinates.
	std::vector<int8> CornerSides(Indices.size(), -1);

	for (size_t First = 0; First < Indices.size(); First += 3)
	{
		const uint32 Corners[3] = {Indices[First], Indices[First + 1], Indices[First + 2]};
		const FVertex& A = Vertices[Corners[0]];
		const FVertex& B = Vertices[Corners[1]];
		const FVertex& C = Vertices[Corners[2]];
		const glm::vec3 Edge1 = B.Position - A.Position;
		const glm::vec3 Edge2 = C.Position - A.Position;
		// A triangle with (next to) no area, such as one whose corners meet at a pole, points nowhere in particular.
		const float Scale =
			std::max({glm::dot(Edge1, Edge1), glm::dot(Edge2, Edge2), glm::dot(Edge2 - Edge1, Edge2 - Edge1)});
		if (!(glm::length(glm::cross(Edge1, Edge2)) > 1e-6f * Scale))
		{
			continue;
		}
		const glm::vec2 Delta1 = B.UV - A.UV;
		const glm::vec2 Delta2 = C.UV - A.UV;
		const float Determinant = Delta1.x * Delta2.y - Delta2.x * Delta1.y;
		if (!std::isfinite(Determinant) || std::abs(Determinant) < 1e-12f)
		{
			continue;
		}
		// Where U and V grow across the triangle.
		const glm::vec3 AlongU = (Edge1 * Delta2.y - Edge2 * Delta1.y) / Determinant;
		const glm::vec3 AlongV = (Edge2 * Delta1.x - Edge1 * Delta2.x) / Determinant;
		for (uint32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVertex& Vertex = Vertices[Corners[Corner]];
			const glm::vec3 Normal = NormalizeOr(Vertex.Normal, glm::vec3(0.0f, 1.0f, 0.0f));
			const glm::vec3 Tangent = AlongU - Normal * glm::dot(Normal, AlongU);
			const float Length = glm::length(Tangent);
			if (!std::isfinite(Length) || Length < 1e-12f)
			{
				continue;
			}
			// Up the texture is where V shrinks.
			const int8 Side = glm::dot(glm::cross(Normal, Tangent), -AlongV) >= 0.0f ? 0 : 1;
			const glm::vec3 ToNext = Vertices[Corners[(Corner + 1) % 3]].Position - Vertex.Position;
			const glm::vec3 ToPrevious = Vertices[Corners[(Corner + 2) % 3]].Position - Vertex.Position;
			const float Cosine =
				glm::dot(NormalizeOr(ToNext, glm::vec3(0.0f)), NormalizeOr(ToPrevious, glm::vec3(0.0f)));
			const float Angle = std::acos(std::clamp(Cosine, -1.0f, 1.0f));
			if (!(Angle > 0.0f))
			{
				continue;
			}
			FSums& Sum = Sums[Corners[Corner]];
			Sum.Tangent[static_cast<size_t>(Side)] += Tangent / Length * Angle;
			Sum.Weight[static_cast<size_t>(Side)] += Angle;
			CornerSides[First + Corner] = Side;
		}
	}

	const size_t NumOriginal = Vertices.size();
	// For split vertices, the index of the mirrored copy.
	std::vector<uint32> MirroredCopy(NumOriginal, 0);
	for (size_t Index = 0; Index < NumOriginal; ++Index)
	{
		const FSums& Sum = Sums[Index];
		const glm::vec3 Normal = NormalizeOr(Vertices[Index].Normal, glm::vec3(0.0f, 1.0f, 0.0f));
		const glm::vec3 Fallback = GetAnyPerpendicular(Normal);
		const auto MakeTangent = [&](size_t Side)
		{
			const glm::vec3 Tangent = NormalizeOr(Sum.Tangent[Side], Fallback);
			return glm::vec4(NormalizeOr(Tangent - Normal * glm::dot(Normal, Tangent), Fallback),
							 Side == 0 ? 1.0f : -1.0f);
		};
		const bool bRight = Sum.Weight[0] > 0.0f;
		const bool bMirrored = Sum.Weight[1] > 0.0f;
		Vertices[Index].Tangent = bMirrored && !bRight ? MakeTangent(1) : MakeTangent(0);
		if (bRight && bMirrored)
		{
			FVertex Copy = Vertices[Index];
			Copy.Tangent = MakeTangent(1);
			MirroredCopy[Index] = static_cast<uint32>(Vertices.size());
			Vertices.push_back(Copy);
			if (IsSkinned())
			{
				const FSkinWeights Skin = SkinWeights[Index];
				SkinWeights.push_back(Skin);
			}
		}
	}
	for (size_t Corner = 0; Corner < Indices.size(); ++Corner)
	{
		const uint32 Index = Indices[Corner];
		if (CornerSides[Corner] == 1 && MirroredCopy[Index] != 0)
		{
			Indices[Corner] = MirroredCopy[Index];
		}
	}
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
	// U grows along U, and the top row (V = 0) is at +V, so cross(Normal, U) = V is up the texture.
	const glm::vec4 Tangent(U, 1.0f);
	Mesh.Vertices.push_back({Center - Du - Dv, Normal, {0.0f, 1.0f}, Tangent});
	Mesh.Vertices.push_back({Center + Du - Dv, Normal, {1.0f, 1.0f}, Tangent});
	Mesh.Vertices.push_back({Center + Du + Dv, Normal, {1.0f, 0.0f}, Tangent});
	Mesh.Vertices.push_back({Center - Du + Dv, Normal, {0.0f, 0.0f}, Tangent});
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
		// The poles exactly on the axis: sin(Pi) in floats is not quite 0.
		const float SinTheta = Ring == 0 || Ring == Rings ? 0.0f : std::sin(Theta);
		const float CosTheta = Ring == 0 ? 1.0f : Ring == Rings ? -1.0f : std::cos(Theta);
		for (uint32 Segment = 0; Segment <= Segments; ++Segment)
		{
			const float Phi = 2.0f * Pi * static_cast<float>(Segment) / static_cast<float>(Segments);
			const glm::vec3 Normal(SinTheta * std::cos(Phi), CosTheta, SinTheta * std::sin(Phi));
			Mesh.Vertices.push_back({Normal * Radius,
									 Normal,
									 {static_cast<float>(Segment) / static_cast<float>(Segments),
									  static_cast<float>(Ring) / static_cast<float>(Rings)},
									 glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)});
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
	Mesh.ComputeTangents();
	return Mesh;
}
