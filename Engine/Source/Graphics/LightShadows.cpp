#include "Graphics/LightShadows.h"

#include "Core/Assert.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iterator>

namespace
{
/** The largest square is this part of the atlas's width, and the smallest this. */
constexpr uint32 LargestPart = 4;
constexpr uint32 SmallestPart = 64;
constexpr uint32 MinSize = 16;

/** The way each face of a point light looks, and the way that is up in its image. The shader finds the face of a
 * direction by the axis it goes along most. */
constexpr std::array<std::array<glm::vec3, 2>, 6> PointLightFaces = {{
	{{glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)}},
	{{glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)}},
	{{glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)}},
	{{glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)}},
	{{glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f)}},
	{{glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f)}},
}};

/** All that a face sees is between these points. */
std::array<glm::vec3, 5> GetCorners(const FLocalLight& Light, const FShadowFace& Face)
{
	const glm::vec3 Ahead = Light.Position - Face.Axes[2] * Light.Radius;
	const glm::vec3 Right = Face.Axes[0] * (Light.Radius * Face.TanHalfAngle);
	const glm::vec3 Up = Face.Axes[1] * (Light.Radius * Face.TanHalfAngle);
	return {Light.Position, Ahead - Right - Up, Ahead + Right - Up, Ahead - Right + Up, Ahead + Right + Up};
}

/** Sets what depends on the size of a face's square. */
void SetProjection(const FLocalLight& Light, FShadowFace& Face)
{
	const float Size = static_cast<float>(Face.Size);
	Face.TanHalfAngle *= Size / (Size - 2.0f * static_cast<float>(FShadowFace::Margin));
	const float Depth = Face.Far - Face.Near;
	glm::mat4 Projection(0.0f);
	Projection[0][0] = 1.0f / Face.TanHalfAngle;
	Projection[1][1] = 1.0f / Face.TanHalfAngle;
	Projection[2][2] = -Face.Far / Depth;
	Projection[2][3] = -1.0f;
	Projection[3][2] = -Face.Far * Face.Near / Depth;
	glm::mat4 WorldToLight(glm::transpose(Face.Axes));
	WorldToLight[3] = glm::vec4(-(glm::transpose(Face.Axes) * Light.Position), 1.0f);
	Face.ViewProjection = Projection * WorldToLight;
}

/** Every second bit of a number, from the lowest: the way back from a number on a Z-shaped curve through a square. */
uint32 TakeEverySecondBit(uint32 Bits)
{
	uint32 Result = 0;
	for (uint32 Bit = 0; Bit < 16; ++Bit)
	{
		Result |= (Bits >> (2 * Bit) & 1u) << Bit;
	}
	return Result;
}

/** A light that casts shadows, while it is looked for room for it. */
struct FCandidate
{
	uint32 Light = 0;
	/** How large it is in the image: from 1 on it is as high as that, or more. */
	float Importance = 0.0f;
	uint32 Size = 0;
	uint32 NumSeen = 0;
};
} // namespace

FLightShadows
FitLightShadows(const FCameraView& View, float AspectRatio, std::span<const FLocalLight> Lights, uint32 AtlasSize)
{
	PP_CHECK(std::has_single_bit(AtlasSize));
	FLightShadows Result;
	Result.FirstFaces.assign(Lights.size(), FLightShadows::NoFaces);
	const uint32 LargestSize = std::max(AtlasSize / LargestPart, MinSize);
	const uint32 SmallestSize = std::max(AtlasSize / SmallestPart, MinSize);

	const FFrustum Frustum(View.GetViewProjectionMatrix(AspectRatio));
	const glm::vec3 CameraPosition(View.CameraToWorld[3]);
	const float ImageScale = View.Camera.GetProjectionMatrix(AspectRatio)[1][1];
	std::vector<FCandidate> Candidates;
	for (uint32 Index = 0; Index < Lights.size(); ++Index)
	{
		const FLocalLight& Light = Lights[Index];
		if (!Light.bCastShadows)
		{
			continue;
		}
		FCandidate Candidate;
		Candidate.Light = Index;
		const float Distance = std::max(glm::distance(CameraPosition, Light.BoundsCenter), Light.BoundsRadius);
		Candidate.Importance = Light.BoundsRadius * ImageScale / Distance;
		const float Wanted = std::min(Candidate.Importance, 1.0f) * static_cast<float>(LargestSize);
		Candidate.Size = std::clamp(std::bit_ceil(static_cast<uint32>(Wanted)), SmallestSize, LargestSize);
		Result.FirstFaces[Index] = static_cast<uint32>(Result.Faces.size());
		for (uint32 FaceIndex = 0; FaceIndex < GetNumShadowFaces(Light); ++FaceIndex)
		{
			FShadowFace& Face = Result.Faces.emplace_back();
			if (Light.bSpot)
			{
				Face.Axes = Light.Axes;
				Face.TanHalfAngle = std::tan(Light.OuterAngle);
			}
			else
			{
				const auto& [Look, Up] = PointLightFaces[FaceIndex];
				Face.Axes = glm::mat3(glm::cross(Look, Up), Up, -Look);
			}
			// What is in the light itself, such as the glass of a bulb, is not in its way.
			Face.Far = Light.Radius;
			Face.Near = std::clamp(std::max(Light.SourceRadius, Light.Radius * 0.001f), 0.001f, Light.Radius * 0.5f);
			if (Frustum.Intersects(GetCorners(Light, Face)))
			{
				Face.Size = Candidate.Size;
				++Candidate.NumSeen;
			}
		}
		Candidates.push_back(Candidate);
	}

	// Squares of these sizes fill the atlas without gaps, the large ones first, so there is room as long as all of them
	// together are not larger than it.
	const auto GetArea = [](const FCandidate& Candidate)
	{ return static_cast<uint64>(Candidate.Size) * Candidate.Size * Candidate.NumSeen; };
	uint64 Area = 0;
	for (const FCandidate& Candidate : Candidates)
	{
		Area += GetArea(Candidate);
	}
	while (Area > static_cast<uint64>(AtlasSize) * AtlasSize)
	{
		const auto Reduced =
			std::max_element(Candidates.begin(),
							 Candidates.end(),
							 [](const FCandidate& A, const FCandidate& B)
							 { return A.Size != B.Size ? A.Size < B.Size : A.Importance > B.Importance; });
		Area -= GetArea(*Reduced);
		if (Reduced->Size > SmallestSize)
		{
			Reduced->Size /= 2;
			Area += GetArea(*Reduced);
		}
		else
		{
			Result.FirstFaces[Reduced->Light] = FLightShadows::NoFaces;
			++Result.NumWithoutRoom;
			Candidates.erase(Reduced);
		}
	}

	std::stable_sort(
		Candidates.begin(), Candidates.end(), [](const FCandidate& A, const FCandidate& B) { return A.Size > B.Size; });
	uint32 NumUsed = 0; // of the smallest squares, along a Z-shaped curve
	std::vector<FShadowFace> Faces;
	for (const FCandidate& Candidate : Candidates)
	{
		const FLocalLight& Light = Lights[Candidate.Light];
		uint32& First = Result.FirstFaces[Candidate.Light];
		const uint32 OldFirst = First;
		First = static_cast<uint32>(Faces.size());
		for (uint32 FaceIndex = 0; FaceIndex < GetNumShadowFaces(Light); ++FaceIndex)
		{
			FShadowFace& Face = Faces.emplace_back(Result.Faces[OldFirst + FaceIndex]);
			if (Face.Size == 0)
			{
				continue;
			}
			Face.Size = Candidate.Size;
			Face.Corner = glm::uvec2(TakeEverySecondBit(NumUsed), TakeEverySecondBit(NumUsed >> 1)) * SmallestSize;
			const uint32 Width = Candidate.Size / SmallestSize;
			NumUsed += Width * Width;
			SetProjection(Light, Face);
		}
	}
	Result.Faces = std::move(Faces);
	return Result;
}

void FindShadowCasters(std::span<const FLocalLight> Lights, std::span<const FShadowMesh> Meshes, FLightShadows& Shadows)
{
	/** A ball around a mesh, which is quick to compare with a light's. */
	struct FBall
	{
		glm::vec3 Center{0.0f};
		float Radius = 0.0f;
		uint32 Mesh = 0;
	};
	std::vector<FBall> Balls;
	Balls.reserve(Meshes.size());
	for (uint32 Index = 0; Index < Meshes.size(); ++Index)
	{
		const FShadowMesh& Mesh = Meshes[Index];
		if (Mesh.bCastsShadow)
		{
			const glm::vec3 HalfExtent = Mesh.Bounds.GetExtent() * 0.5f;
			const float Radius = glm::length(glm::vec3(Mesh.World[0])) * HalfExtent.x +
								 glm::length(glm::vec3(Mesh.World[1])) * HalfExtent.y +
								 glm::length(glm::vec3(Mesh.World[2])) * HalfExtent.z;
			Balls.push_back({glm::vec3(Mesh.World * glm::vec4(Mesh.Bounds.GetCenter(), 1.0f)), Radius, Index});
		}
	}

	std::vector<uint32> Near;
	for (size_t LightIndex = 0; LightIndex < Lights.size(); ++LightIndex)
	{
		if (Shadows.FirstFaces[LightIndex] == FLightShadows::NoFaces)
		{
			continue;
		}
		const FLocalLight& Light = Lights[LightIndex];
		Near.clear();
		for (const FBall& Ball : Balls)
		{
			const glm::vec3 Between = Ball.Center - Light.BoundsCenter;
			const float Reach = Ball.Radius + Light.BoundsRadius;
			if (glm::dot(Between, Between) <= Reach * Reach)
			{
				Near.push_back(Ball.Mesh);
			}
		}
		for (uint32 FaceIndex = 0; FaceIndex < GetNumShadowFaces(Light); ++FaceIndex)
		{
			FShadowFace& Face = Shadows.Faces[Shadows.FirstFaces[LightIndex] + FaceIndex];
			if (Face.Size == 0)
			{
				continue;
			}
			const FFrustum Frustum(Face.ViewProjection);
			std::copy_if(Near.begin(),
						 Near.end(),
						 std::back_inserter(Face.Casters),
						 [&](uint32 Mesh) { return Frustum.Intersects(Meshes[Mesh].Bounds, Meshes[Mesh].World); });
		}
	}
}
