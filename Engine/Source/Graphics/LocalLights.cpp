#include "Graphics/LocalLights.h"

#include "Core/MeshData.h"
#include "Core/Scene.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

namespace
{
constexpr float MaxOuterConeAngle = 80.0f;
/** Metres: a light without a size would be infinitely bright where it is. */
constexpr float MinSourceRadius = 0.001f;

bool IsFinite(const glm::vec3& Vector)
{
	return std::isfinite(Vector.x) && std::isfinite(Vector.y) && std::isfinite(Vector.z);
}

/** What point and spot lights have in common; nothing for a light that gives none. */
template <typename LightType>
std::optional<FLocalLight> MakeLight(const LightType& Component, const glm::mat4& World)
{
	FLocalLight Light;
	Light.Position = glm::vec3(World[3]);
	Light.Color = glm::max(Component.Color, glm::vec3(0.0f)) * Component.Intensity;
	Light.Radius = Component.AttenuationRadius;
	Light.SourceRadius = std::max(Component.SourceRadius, MinSourceRadius);
	Light.bCastShadows = Component.bCastShadows;
	Light.ShadowBias = std::max(Component.ShadowBias, 0.0f);
	Light.BoundsCenter = Light.Position;
	Light.BoundsRadius = Light.Radius;
	const bool bShines = Light.Color.r + Light.Color.g + Light.Color.b > 0.0f && Light.Radius > 0.0f;
	if (!bShines || !IsFinite(Light.Position) || !IsFinite(Light.Color) || !std::isfinite(Light.Radius) ||
		!std::isfinite(Light.SourceRadius) || !std::isfinite(Light.ShadowBias))
	{
		return std::nullopt;
	}
	return Light;
}

/** Makes it a spot light; false if there is no saying where it shines. */
bool AddCone(const FSpotLightComponent& Component, const glm::mat4& World, FLocalLight& Light)
{
	const glm::vec3 Forward = -glm::normalize(glm::vec3(World[2]));
	if (!IsFinite(Forward) || !std::isfinite(Component.InnerConeAngle) || !std::isfinite(Component.OuterConeAngle))
	{
		return false;
	}
	const glm::vec3 AnyUp = std::abs(Forward.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
	const glm::vec3 Right = glm::normalize(glm::cross(Forward, AnyUp));
	Light.Axes = glm::mat3(Right, glm::cross(Right, Forward), -Forward);
	Light.bSpot = true;
	Light.OuterAngle = glm::radians(glm::clamp(Component.OuterConeAngle, 1.0f, MaxOuterConeAngle));
	// A cone needs an edge of some width.
	Light.InnerAngle = glm::clamp(glm::radians(Component.InnerConeAngle), 0.0f, Light.OuterAngle * 0.999f);
	// Around the tip and the rim of the cone, which is round at its end.
	const float CosOuter = std::cos(Light.OuterAngle);
	const bool bWide = Light.OuterAngle > glm::quarter_pi<float>();
	Light.BoundsRadius = bWide ? Light.Radius * std::sin(Light.OuterAngle) : Light.Radius / (2.0f * CosOuter);
	Light.BoundsCenter = Light.Position + Forward * (bWide ? Light.Radius * CosOuter : Light.BoundsRadius);
	return true;
}

/** The cells from First to Last, in numbers of cells, of a part of the image that goes from -1 to 1. */
glm::ivec2 GetCells(float From, float To, uint32 Count)
{
	const float Cells = static_cast<float>(Count);
	const auto GetCell = [Cells](float Position)
	{ return static_cast<int32>(glm::clamp(std::floor((Position * 0.5f + 0.5f) * Cells), -1.0f, Cells)); };
	return glm::ivec2(std::max(GetCell(From), 0), std::min(GetCell(To), static_cast<int32>(Count) - 1));
}
} // namespace

std::vector<FLocalLight> GetLocalLights(const FScene& Scene, FEntity Entity)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const FPointLightComponent* Point = Registry.FindComponent<FPointLightComponent>(Entity);
	const FSpotLightComponent* Spot = Registry.FindComponent<FSpotLightComponent>(Entity);
	std::vector<FLocalLight> Lights;
	const glm::mat4 World = Point != nullptr || Spot != nullptr ? Scene.GetWorldMatrix(Entity) : glm::mat4(1.0f);
	if (Point != nullptr)
	{
		if (const std::optional<FLocalLight> Light = MakeLight(*Point, World))
		{
			Lights.push_back(*Light);
		}
	}
	if (Spot != nullptr)
	{
		std::optional<FLocalLight> Light = MakeLight(*Spot, World);
		if (Light && AddCone(*Spot, World, *Light))
		{
			Lights.push_back(*Light);
		}
	}
	return Lights;
}

std::vector<FLocalLight>
GatherLocalLights(const FScene& Scene, const FFrustum& Frustum, const FOcclusionBuffer& Occlusion)
{
	std::vector<FLocalLight> Lights;
	const auto AddSeen = [&](FEntity Entity)
	{
		const std::vector<FLocalLight> OfEntity = GetLocalLights(Scene, Entity);
		std::copy_if(
			OfEntity.begin(),
			OfEntity.end(),
			std::back_inserter(Lights),
			[&](const FLocalLight& Light)
			{
				const FBounds Bounds{Light.BoundsCenter - Light.BoundsRadius, Light.BoundsCenter + Light.BoundsRadius};
				return Frustum.Intersects(Bounds, glm::mat4(1.0f)) && !Occlusion.IsHidden(Bounds, glm::mat4(1.0f));
			});
	};
	const FRegistry& Registry = Scene.GetRegistry();
	Registry.ForEach<FPointLightComponent>([&](FEntity Entity, const FPointLightComponent&) { AddSeen(Entity); });
	Registry.ForEach<FSpotLightComponent>(
		[&](FEntity Entity, const FSpotLightComponent&)
		{
			// One with both is in already.
			if (!Registry.HasComponent<FPointLightComponent>(Entity))
			{
				AddSeen(Entity);
			}
		});
	return Lights;
}

uint32 FLightClusters::GetCluster(const glm::vec2& Point, float Depth) const
{
	const auto Clamp = [](float Cell, uint32 Count)
	{ return static_cast<uint32>(glm::clamp(std::floor(Cell), 0.0f, static_cast<float>(Count - 1))); };
	const uint32 X = Clamp(Point.x * static_cast<float>(CountX), CountX);
	const uint32 Y = Clamp(Point.y * static_cast<float>(CountY), CountY);
	const uint32 Z = Clamp(std::log2(Depth) * SliceScale + SliceOffset, CountZ);
	return X + CountX * (Y + CountY * Z);
}

FLightClusters MakeLightClusters(const FCameraView& View, float AspectRatio, std::span<const FLocalLight> Lights)
{
	constexpr uint32 NumClusters = FLightClusters::CountX * FLightClusters::CountY * FLightClusters::CountZ;
	FLightClusters Result;
	Result.Clusters.assign(NumClusters, glm::uvec2(0));
	if (Lights.empty())
	{
		return Result;
	}

	// The box around each light as the camera sees it: x to the right, y up and z the depth in front of it.
	struct FViewBox
	{
		glm::vec3 Center{0.0f};
		glm::vec3 HalfSize{0.0f};
	};
	const glm::mat4 WorldToView = glm::inverse(View.CameraToWorld);
	const glm::mat3 Rows = glm::transpose(glm::mat3(WorldToView));
	// A camera's entity can be scaled, though there is no reason to.
	const glm::vec3 Stretch(glm::length(Rows[0]), glm::length(Rows[1]), glm::length(Rows[2]));
	const float Near = std::max(View.Camera.NearPlane, 1e-4f);
	float Farthest = 2.0f * Near;
	std::vector<FViewBox> Boxes;
	Boxes.reserve(Lights.size());
	for (const FLocalLight& Light : Lights)
	{
		FViewBox Box{glm::vec3(WorldToView * glm::vec4(Light.BoundsCenter, 1.0f)), Stretch * Light.BoundsRadius};
		Box.Center.z = -Box.Center.z;
		Farthest = std::max(Farthest, std::min(Box.Center.z + Box.HalfSize.z, View.Camera.FarPlane));
		Boxes.push_back(Box);
	}

	// The first slice goes from the camera to FirstEnd. Each of the others is as many times as long as the one before
	// as it takes to get to the farthest light, which makes clusters about as long as they are wide.
	constexpr float LengthOfRest = 200.0f;
	const float FirstEnd = std::max(Near, Farthest / LengthOfRest);
	Result.SliceScale = static_cast<float>(FLightClusters::CountZ - 1) / std::log2(Farthest / FirstEnd);
	Result.SliceOffset = 1.0f - std::log2(FirstEnd) * Result.SliceScale;
	const auto GetSliceStart = [&](uint32 Slice)
	{ return Slice == 0 ? Near : std::exp2((static_cast<float>(Slice) - Result.SliceOffset) / Result.SliceScale); };

	const glm::mat4 Projection = View.Camera.GetProjectionMatrix(AspectRatio);
	std::vector<glm::uvec2> Entries; // cluster and light
	for (uint32 Index = 0; Index < Boxes.size() && Result.bComplete; ++Index)
	{
		const FViewBox& Box = Boxes[Index];
		for (uint32 Slice = 0; Slice < FLightClusters::CountZ; ++Slice)
		{
			const float SliceEnd = Slice + 1 < FLightClusters::CountZ ? GetSliceStart(Slice + 1) : View.Camera.FarPlane;
			const float From = std::max(GetSliceStart(Slice), Box.Center.z - Box.HalfSize.z);
			const float To = std::min(SliceEnd, Box.Center.z + Box.HalfSize.z);
			if (From > To)
			{
				continue;
			}
			// How wide the sphere is there: less in front of and behind its middle.
			const float ToMiddle = (Box.Center.z - glm::clamp(Box.Center.z, From, To)) / Box.HalfSize.z;
			const float Width = std::sqrt(std::max(1.0f - ToMiddle * ToMiddle, 0.0f));
			const glm::vec2 Min = glm::vec2(Box.Center) - glm::vec2(Box.HalfSize) * Width;
			const glm::vec2 Max = glm::vec2(Box.Center) + glm::vec2(Box.HalfSize) * Width;
			const glm::ivec2 X = GetCells(std::min(Min.x / From, Min.x / To) * Projection[0][0],
										  std::max(Max.x / From, Max.x / To) * Projection[0][0],
										  FLightClusters::CountX);
			// Rows count from the top, where y is the largest.
			const glm::ivec2 Y = GetCells(-std::max(Max.y / From, Max.y / To) * Projection[1][1],
										  -std::min(Min.y / From, Min.y / To) * Projection[1][1],
										  FLightClusters::CountY);
			for (int32 Row = Y.x; Row <= Y.y; ++Row)
			{
				for (int32 Column = X.x; Column <= X.y; ++Column)
				{
					const uint32 Cluster =
						static_cast<uint32>(Column) +
						FLightClusters::CountX * (static_cast<uint32>(Row) + FLightClusters::CountY * Slice);
					Entries.push_back(glm::uvec2(Cluster, Index));
				}
			}
		}
		if (Entries.size() > FLightClusters::MaxEntries)
		{
			Entries.resize(FLightClusters::MaxEntries);
			Result.bComplete = false;
		}
	}

	// All lights of a cluster one after the other.
	for (const glm::uvec2& Entry : Entries)
	{
		++Result.Clusters[Entry.x].y;
	}
	uint32 First = 0;
	for (glm::uvec2& Cluster : Result.Clusters)
	{
		Cluster.x = First;
		First += Cluster.y;
		Cluster.y = 0;
	}
	Result.Lights.resize(Entries.size());
	for (const glm::uvec2& Entry : Entries)
	{
		glm::uvec2& Cluster = Result.Clusters[Entry.x];
		Result.Lights[Cluster.x + Cluster.y++] = Entry.y;
	}
	return Result;
}
