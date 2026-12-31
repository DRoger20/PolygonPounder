#include "Graphics/ShadowCascades.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace
{
/** A box in light space. */
struct FLightBox
{
	glm::vec3 Center{0.0f};
	glm::vec3 HalfExtent{0.0f};
};

FLightBox GetLightBox(const FShadowMesh& Mesh, const glm::mat4& WorldToLight)
{
	const glm::mat4 MeshToLight = WorldToLight * Mesh.World;
	const glm::vec3 HalfExtent = Mesh.Bounds.GetExtent() * 0.5f;
	FLightBox Box;
	Box.Center = glm::vec3(MeshToLight * glm::vec4(Mesh.Bounds.GetCenter(), 1.0f));
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Box.HalfExtent += glm::abs(glm::vec3(MeshToLight[Axis])) * HalfExtent[Axis];
	}
	return Box;
}

bool IsFinite(const FLightBox& Box)
{
	const glm::vec3 Sum = glm::abs(Box.Center) + Box.HalfExtent;
	return std::isfinite(Sum.x + Sum.y + Sum.z);
}

/** Leaves of a convex polygon what is on the side of a line where Sign * Point[Axis] is at most Limit. */
void ClipPolygon(std::vector<glm::vec3>& Polygon, int32 Axis, float Sign, float Limit)
{
	std::vector<glm::vec3> Clipped;
	for (size_t Index = 0; Index < Polygon.size(); ++Index)
	{
		const glm::vec3& From = Polygon[Index];
		const glm::vec3& To = Polygon[(Index + 1) % Polygon.size()];
		const float FromOutside = Sign * From[Axis] - Limit;
		const float ToOutside = Sign * To[Axis] - Limit;
		if (FromOutside <= 0.0f)
		{
			Clipped.push_back(From);
		}
		if ((FromOutside < 0.0f && ToOutside > 0.0f) || (FromOutside > 0.0f && ToOutside < 0.0f))
		{
			Clipped.push_back(glm::mix(From, To, FromOutside / (FromOutside - ToOutside)));
		}
	}
	Polygon = std::move(Clipped);
}

/**
 * How near to the light a mesh's box gets over a square of light space, or nothing if it is not there. For boxes that
 * reach far beyond the square, such as the ground's, that is a lot less near than anywhere.
 */
std::optional<float>
GetNearestDepth(const FShadowMesh& Mesh, const glm::mat4& WorldToLight, const glm::vec2& Center, float HalfWidth)
{
	const glm::mat4 MeshToLight = WorldToLight * Mesh.World;
	std::optional<float> Nearest;
	for (int32 Face = 0; Face < 6; ++Face)
	{
		const int32 Axis = Face / 2;
		const int32 AxisU = (Axis + 1) % 3;
		const int32 AxisV = (Axis + 2) % 3;
		std::vector<glm::vec3> Polygon;
		for (const glm::ivec2 Corner : {glm::ivec2(0, 0), glm::ivec2(1, 0), glm::ivec2(1, 1), glm::ivec2(0, 1)})
		{
			glm::vec3 Point;
			Point[Axis] = Face % 2 == 0 ? Mesh.Bounds.Min[Axis] : Mesh.Bounds.Max[Axis];
			Point[AxisU] = Corner.x == 0 ? Mesh.Bounds.Min[AxisU] : Mesh.Bounds.Max[AxisU];
			Point[AxisV] = Corner.y == 0 ? Mesh.Bounds.Min[AxisV] : Mesh.Bounds.Max[AxisV];
			Polygon.push_back(glm::vec3(MeshToLight * glm::vec4(Point, 1.0f)));
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			ClipPolygon(Polygon, Side, 1.0f, Center[Side] + HalfWidth);
			ClipPolygon(Polygon, Side, -1.0f, HalfWidth - Center[Side]);
		}
		for (const glm::vec3& Point : Polygon)
		{
			Nearest = std::min(Nearest.value_or(Point.z), Point.z);
		}
	}
	return Nearest;
}

/** A piece of the way in front of the camera. */
struct FSlice
{
	float Near = 0.0f;
	float Far = 0.0f;
	/** The sphere around all the camera sees in it: how far its middle is in front of the camera. */
	float CenterDepth = 0.0f;
	float Radius = 0.0f;
};

std::array<FSlice, MaxShadowCascades> MakeSlices(const FCameraComponent& Camera, float AspectRatio, float Distance)
{
	// Each piece is this many times as long as the one before (Unreal's default distribution).
	constexpr float Growth = 3.0f;
	float Total = 0.0f;
	float Length = 1.0f;
	std::array<float, MaxShadowCascades> Ends{};
	for (float& End : Ends)
	{
		Total += Length;
		End = Total;
		Length *= Growth;
	}

	// The square of how far the corners of the image are from its middle, at a depth of 1.
	const float TanHalfFov = std::tan(glm::radians(Camera.FovYDegrees) * 0.5f);
	const float Corner2 = TanHalfFov * TanHalfFov * (1.0f + AspectRatio * AspectRatio);
	std::array<FSlice, MaxShadowCascades> Slices;
	float Near = Camera.NearPlane;
	for (uint32 Index = 0; Index < MaxShadowCascades; ++Index)
	{
		FSlice& Slice = Slices[Index];
		Slice.Near = Near;
		Slice.Far = std::max(Near, Distance * Ends[Index] / Total);
		// As far from the corners at the near end as from those at the far end, but not behind the far end.
		Slice.CenterDepth = std::min((Slice.Near + Slice.Far) * 0.5f * (1.0f + Corner2), Slice.Far);
		const float ToFarEnd = Slice.Far - Slice.CenterDepth;
		Slice.Radius = std::sqrt(ToFarEnd * ToFarEnd + Slice.Far * Slice.Far * Corner2);
		Near = Slice.Far;
	}
	return Slices;
}
} // namespace

glm::mat4 FShadowCascades::GetViewProjection(const FShadowCascade& Cascade) const
{
	const float Scale = 2.0f / Cascade.Width;
	glm::mat4 LightToClip(1.0f);
	LightToClip[0][0] = Scale;
	LightToClip[1][1] = Scale;
	LightToClip[2][2] = 1.0f / Cascade.DepthRange;
	LightToClip[3] =
		glm::vec4(-Cascade.Center.x * Scale, -Cascade.Center.y * Scale, -Cascade.NearDepth / Cascade.DepthRange, 1.0f);
	return LightToClip * WorldToLight;
}

FShadowCascades FitShadowCascades(const FCameraView& View,
								  float AspectRatio,
								  const glm::vec3& LightDirection,
								  float Distance,
								  uint32 MapSize,
								  std::span<const FShadowMesh> Meshes)
{
	const FCameraComponent& Camera = View.Camera;
	FShadowCascades Result;
	Result.Distance = std::min(Distance, Camera.FarPlane);
	// Written so NaN distances fail too.
	if (!(Result.Distance > Camera.NearPlane) || MapSize == 0)
	{
		return Result;
	}
	const glm::vec3 Up = std::abs(LightDirection.y) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
	Result.WorldToLight =
		glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 1.0f, -1.0f)) * glm::lookAtRH(glm::vec3(0.0f), LightDirection, Up);

	// ---- Where the meshes are, and how far in front of the camera those that show shadows ----
	const glm::vec3 Eye(View.CameraToWorld[3]);
	const glm::vec3 Forward = -glm::normalize(glm::vec3(View.CameraToWorld[2]));
	std::vector<FLightBox> Boxes;
	Boxes.reserve(Meshes.size());
	glm::vec3 AllMin(std::numeric_limits<float>::max());
	glm::vec3 AllMax(std::numeric_limits<float>::lowest());
	float NearestShown = std::numeric_limits<float>::max();
	float FarthestShown = std::numeric_limits<float>::lowest();
	bool bAnyCaster = false;
	const glm::vec3 ForwardInLight = glm::mat3(Result.WorldToLight) * Forward;
	const glm::vec3 EyeInLight(Result.WorldToLight * glm::vec4(Eye, 1.0f));
	for (const FShadowMesh& Mesh : Meshes)
	{
		const FLightBox& Box = Boxes.emplace_back(GetLightBox(Mesh, Result.WorldToLight));
		if (!IsFinite(Box))
		{
			continue;
		}
		AllMin = glm::min(AllMin, Box.Center - Box.HalfExtent);
		AllMax = glm::max(AllMax, Box.Center + Box.HalfExtent);
		bAnyCaster = bAnyCaster || Mesh.bCastsShadow;
		if (Mesh.bShowsShadow)
		{
			// Of the mesh's own box, since the one in light space can be a lot larger.
			const glm::vec3 AlongAxes = glm::abs(Forward * glm::mat3(Mesh.World));
			const float Depth = glm::dot(Box.Center - EyeInLight, ForwardInLight);
			const float HalfDepth = glm::dot(AlongAxes, Mesh.Bounds.GetExtent() * 0.5f);
			NearestShown = std::min(NearestShown, Depth - HalfDepth);
			FarthestShown = std::max(FarthestShown, Depth + HalfDepth);
		}
	}
	if (!bAnyCaster || NearestShown > FarthestShown)
	{
		return Result;
	}

	// ---- The squares ----
	const glm::vec3 AllCenter = (AllMin + AllMax) * 0.5f;
	const float AllRadius = std::max({AllMax.x - AllMin.x, AllMax.y - AllMin.y, 1.0f}) * 0.5f;
	// Some pixels are left free at the edges: for the squares that move by whole ones, and so that a shadow's edge at
	// the very end of the meshes has something lit beside it.
	const float Pixels = static_cast<float>(std::max(MapSize, 8u));
	const float WidthPerRadius = 2.0f * Pixels / (Pixels - 4.0f);
	for (const FSlice& Slice : MakeSlices(Camera, AspectRatio, Result.Distance))
	{
		Result.bCoversAll = AllRadius <= Slice.Radius;
		if (!Result.bCoversAll && NearestShown > Slice.Far)
		{
			continue;
		}
		if (FarthestShown < Slice.Near)
		{
			break;
		}
		FShadowCascade& Cascade = Result.Cascades.emplace_back();
		float FarDepth = 0.0f;
		if (Result.bCoversAll)
		{
			Cascade.Center = glm::vec2(AllCenter);
			Cascade.Width = AllRadius * WidthPerRadius;
			FarDepth = AllMax.z;
		}
		else
		{
			const glm::vec3 Center = EyeInLight + ForwardInLight * Slice.CenterDepth;
			Cascade.Width = Slice.Radius * WidthPerRadius;
			const float PixelSize = Cascade.Width / static_cast<float>(MapSize);
			Cascade.Center = glm::floor(glm::vec2(Center) / PixelSize) * PixelSize;
			FarDepth = Center.z + Slice.Radius;
		}

		// ---- What casts a shadow into the square: whatever is over it, however far away ----
		const float HalfWidth = Cascade.Width * 0.5f;
		float NearDepth = FarDepth;
		for (uint32 Index = 0; Index < Boxes.size(); ++Index)
		{
			const FLightBox& Box = Boxes[Index];
			const glm::vec2 Between = glm::abs(glm::vec2(Box.Center) - Cascade.Center) - glm::vec2(Box.HalfExtent);
			std::optional<float> Nearest = Box.Center.z - Box.HalfExtent.z;
			if (!Meshes[Index].bCastsShadow || !IsFinite(Box) || std::max(Between.x, Between.y) > HalfWidth ||
				*Nearest > FarDepth)
			{
				continue;
			}
			if (std::max(Box.HalfExtent.x, Box.HalfExtent.y) > HalfWidth * 0.5f)
			{
				Nearest = GetNearestDepth(Meshes[Index], Result.WorldToLight, Cascade.Center, HalfWidth);
			}
			if (Nearest.has_value() && *Nearest <= FarDepth)
			{
				Cascade.Casters.push_back(Index);
				NearDepth = std::min(NearDepth, *Nearest);
			}
		}
		// Room for rounding, so that nothing is cut off that lies flat at either end.
		constexpr float Margin = 0.1f;
		Cascade.NearDepth = NearDepth - Margin;
		Cascade.DepthRange = FarDepth + Margin - Cascade.NearDepth;
		if (Result.bCoversAll)
		{
			break;
		}
	}
	return Result;
}
