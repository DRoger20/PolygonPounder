#include "Editor/EntityVisuals.h"

#include "Core/PhysicsTypes.h"
#include "Graphics/LocalLights.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace
{
// Icons are drawn with distances to their shapes: x and y from 0 to 1, y downwards, negative inside.

float GetCircleDistance(const glm::vec2& Point, const glm::vec2& Center, float Radius)
{
	return glm::distance(Point, Center) - Radius;
}

float GetStrokeDistance(const glm::vec2& Point, const glm::vec2& From, const glm::vec2& To, float Width)
{
	const glm::vec2 Along = To - From;
	const float Part = glm::clamp(glm::dot(Point - From, Along) / glm::dot(Along, Along), 0.0f, 1.0f);
	return glm::distance(Point, From + Along * Part) - Width * 0.5f;
}

float GetBulbDistance(const glm::vec2& Point)
{
	float Distance = GetCircleDistance(Point, glm::vec2(0.5f, 0.38f), 0.25f);
	Distance = std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.5f, 0.5f), glm::vec2(0.5f, 0.63f), 0.22f));
	Distance = std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.42f, 0.79f), glm::vec2(0.58f, 0.79f), 0.05f));
	return std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.45f, 0.87f), glm::vec2(0.55f, 0.87f), 0.05f));
}

float GetSpotDistance(const glm::vec2& Point)
{
	// The lamp is a cone cut off at the top, the same on both sides of the middle, with three rays below it.
	const glm::vec2 Side(std::abs(Point.x - 0.5f), Point.y);
	const glm::vec2 Outwards = glm::normalize(glm::vec2(0.36f, -0.18f));
	const float Lamp = std::max({glm::dot(Side - glm::vec2(0.08f, 0.12f), Outwards), 0.12f - Side.y, Side.y - 0.48f});
	const float Middle = GetStrokeDistance(Side, glm::vec2(0.0f, 0.6f), glm::vec2(0.0f, 0.86f), 0.06f);
	const float Slanted = GetStrokeDistance(Side, glm::vec2(0.18f, 0.59f), glm::vec2(0.29f, 0.81f), 0.06f);
	return std::min({Lamp, Middle, Slanted});
}

float GetSunDistance(const glm::vec2& Point)
{
	const glm::vec2 Center(0.5f);
	float Distance = GetCircleDistance(Point, Center, 0.18f);
	for (int32 Ray = 0; Ray < 8; ++Ray)
	{
		const float Angle = static_cast<float>(Ray) * glm::quarter_pi<float>();
		const glm::vec2 Way(std::cos(Angle), std::sin(Angle));
		Distance = std::min(Distance, GetStrokeDistance(Point, Center + Way * 0.27f, Center + Way * 0.39f, 0.06f));
	}
	return Distance;
}

float GetParticlesDistance(const glm::vec2& Point)
{
	// They rise, grow and drift apart.
	return std::min({GetCircleDistance(Point, glm::vec2(0.5f, 0.86f), 0.055f),
					 GetCircleDistance(Point, glm::vec2(0.42f, 0.68f), 0.075f),
					 GetCircleDistance(Point, glm::vec2(0.61f, 0.58f), 0.095f),
					 GetCircleDistance(Point, glm::vec2(0.34f, 0.42f), 0.115f),
					 GetCircleDistance(Point, glm::vec2(0.65f, 0.25f), 0.15f)});
}

float GetFogDistance(const glm::vec2& Point)
{
	// A cloud over two banks of fog.
	float Distance = std::min({GetCircleDistance(Point, glm::vec2(0.36f, 0.4f), 0.14f),
							   GetCircleDistance(Point, glm::vec2(0.55f, 0.31f), 0.19f),
							   GetCircleDistance(Point, glm::vec2(0.72f, 0.42f), 0.12f)});
	Distance = std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.34f, 0.48f), glm::vec2(0.74f, 0.48f), 0.12f));
	Distance = std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.2f, 0.68f), glm::vec2(0.72f, 0.68f), 0.07f));
	return std::min(Distance, GetStrokeDistance(Point, glm::vec2(0.32f, 0.83f), glm::vec2(0.84f, 0.83f), 0.07f));
}

float GetStreamedLevelDistance(const glm::vec2& Point)
{
	// A world in four pieces, one of which is not there.
	const auto GetTileDistance = [&Point](const glm::vec2& Center)
	{
		const glm::vec2 Beside = glm::abs(Point - Center) - glm::vec2(0.15f);
		return std::max(Beside.x, Beside.y);
	};
	const float Missing = std::abs(GetTileDistance(glm::vec2(0.69f, 0.31f)) + 0.025f) - 0.025f;
	return std::min({GetTileDistance(glm::vec2(0.31f, 0.31f)),
					 GetTileDistance(glm::vec2(0.31f, 0.69f)),
					 GetTileDistance(glm::vec2(0.69f, 0.69f)),
					 Missing});
}

/** As bright as can be, half way to white, so that dim and dark blue ones have visible icons too. */
glm::vec4 GetIconColor(const glm::vec3& Light)
{
	const float Brightest = std::max({Light.r, Light.g, Light.b});
	// Written so that NaN is white too.
	const glm::vec3 Color = Brightest > 0.0f ? glm::max(Light / Brightest, glm::vec3(0.0f)) : glm::vec3(1.0f);
	return glm::vec4(glm::pow(glm::mix(Color, glm::vec3(1.0f), 0.25f), glm::vec3(1.0f / 2.2f)), 1.0f);
}

/** The part of a circle that begins at AxisX and comes by AxisY: NumParts of 96 lines. */
void AddCircleParts(const glm::vec3& Center,
					const glm::vec3& AxisX,
					const glm::vec3& AxisY,
					int32 NumParts,
					bool bFaint,
					std::vector<FWorldLine>& OutLines)
{
	const auto GetPoint = [&](int32 Index)
	{
		const float Angle = glm::two_pi<float>() * static_cast<float>(Index) / 96.0f;
		return Center + AxisX * std::cos(Angle) + AxisY * std::sin(Angle);
	};
	for (int32 Index = 0; Index < NumParts; ++Index)
	{
		OutLines.push_back({GetPoint(Index), GetPoint(Index + 1), bFaint});
	}
}

void AddCircle(const glm::vec3& Center,
			   const glm::vec3& AxisX,
			   const glm::vec3& AxisY,
			   bool bFaint,
			   std::vector<FWorldLine>& OutLines)
{
	AddCircleParts(Center, AxisX, AxisY, 96, bFaint, OutLines);
}

/** The half of a circle from AxisX by AxisY to the other side. */
void AddArc(const glm::vec3& Center,
			const glm::vec3& AxisX,
			const glm::vec3& AxisY,
			bool bFaint,
			std::vector<FWorldLine>& OutLines)
{
	AddCircleParts(Center, AxisX, AxisY, 48, bFaint, OutLines);
}

void AddCone(const FLocalLight& Light, float Angle, bool bFaint, std::vector<FWorldLine>& OutLines)
{
	const glm::vec3 End = Light.Position - Light.Axes[2] * (Light.Radius * std::cos(Angle));
	const glm::vec3 AxisX = Light.Axes[0] * (Light.Radius * std::sin(Angle));
	const glm::vec3 AxisY = Light.Axes[1] * (Light.Radius * std::sin(Angle));
	AddCircle(End, AxisX, AxisY, bFaint, OutLines);
	for (const glm::vec3& Edge : {AxisX, AxisY, -AxisX, -AxisY})
	{
		OutLines.push_back({Light.Position, End + Edge, bFaint});
	}
}

void AddArrow(const glm::mat4& World, std::vector<FWorldLine>& OutLines)
{
	const glm::vec3 From(World[3]);
	const glm::vec3 Way = -glm::normalize(glm::vec3(World[2]));
	const glm::vec3 Right = glm::normalize(glm::vec3(World[0])) * 0.15f;
	const glm::vec3 Up = glm::normalize(glm::vec3(World[1])) * 0.15f;
	const glm::vec3 Tip = From + Way * 1.5f;
	OutLines.push_back({From, Tip});
	for (const glm::vec3& Side : {Right, Up, -Right, -Up})
	{
		OutLines.push_back({Tip, Tip - Way * 0.35f + Side});
	}
}

/** The edges of a box of Size around the middle of World. */
void AddBox(const glm::vec3& Size, const glm::mat4& World, bool bFaint, std::vector<FWorldLine>& OutLines)
{
	const auto GetCorner = [&Size, &World](uint32 Index)
	{
		const glm::vec3 Side(
			(Index & 1u) != 0 ? 0.5f : -0.5f, (Index & 2u) != 0 ? 0.5f : -0.5f, (Index & 4u) != 0 ? 0.5f : -0.5f);
		return glm::vec3(World * glm::vec4(Side * Size, 1.0f));
	};
	for (uint32 From = 0; From < 8; ++From)
	{
		for (const uint32 Axis : {1u, 2u, 4u})
		{
			if ((From & Axis) == 0)
			{
				OutLines.push_back({GetCorner(From), GetCorner(From | Axis), bFaint});
			}
		}
	}
}

/** The shape of a collider, as physics makes it. Those made from a mesh are where the mesh is, which is seen. */
void AddColliderShape(const FColliderComponent& Collider, const glm::mat4& World, std::vector<FWorldLine>& OutLines)
{
	const glm::mat4 Middle = glm::translate(World, Collider.Offset);
	const glm::vec3 Center(Middle[3]);
	const glm::vec3 Scale(
		glm::length(glm::vec3(World[0])), glm::length(glm::vec3(World[1])), glm::length(glm::vec3(World[2])));
	if (Scale.x <= 0.0f || Scale.y <= 0.0f || Scale.z <= 0.0f)
	{
		return;
	}
	const std::array<glm::vec3, 3> Axes = {
		glm::vec3(World[0]) / Scale.x, glm::vec3(World[1]) / Scale.y, glm::vec3(World[2]) / Scale.z};
	switch (Collider.Shape)
	{
		case EColliderShape::Box:
			AddBox(Collider.HalfExtents * 2.0f, Middle, true, OutLines);
			break;
		case EColliderShape::Sphere:
		{
			const float Radius = std::abs(Collider.HalfExtents.x) * std::max({Scale.x, Scale.y, Scale.z});
			for (size_t Axis = 0; Axis < 3; ++Axis)
			{
				AddCircle(Center, Axes[Axis] * Radius, Axes[(Axis + 1) % 3] * Radius, true, OutLines);
			}
			break;
		}
		case EColliderShape::Capsule:
		{
			const float Radius = std::abs(Collider.HalfExtents.x) * std::max(Scale.x, Scale.z);
			const glm::vec3 Up = Axes[1] * std::abs(Collider.HalfExtents.y) * Scale.y;
			for (const float End : {1.0f, -1.0f})
			{
				const glm::vec3 Round = Axes[1] * Radius * End;
				AddCircle(Center + Up * End, Axes[0] * Radius, Axes[2] * Radius, true, OutLines);
				AddArc(Center + Up * End, Axes[0] * Radius, Round, true, OutLines);
				AddArc(Center + Up * End, Axes[2] * Radius, Round, true, OutLines);
			}
			for (const glm::vec3& Side : {Axes[0] * Radius, Axes[2] * Radius, -Axes[0] * Radius, -Axes[2] * Radius})
			{
				OutLines.push_back({Center - Up + Side, Center + Up + Side, true});
			}
			break;
		}
		case EColliderShape::ConvexHull:
		case EColliderShape::Mesh:
			break;
	}
}

/** Lines between points in the space of World. */
void AddParticleShape(const FParticleSystemComponent& System, const glm::mat4& World, std::vector<FWorldLine>& OutLines)
{
	const auto ToWorld = [&World](const glm::vec3& Point) { return glm::vec3(World * glm::vec4(Point, 1.0f)); };
	const glm::mat3 Axes(World);
	const float Radius = System.ShapeRadius;
	switch (System.Shape)
	{
		case EParticleShape::Cone:
		{
			const float Angle = glm::radians(glm::clamp(System.ConeAngle, 0.0f, 180.0f));
			const float Fastest = std::abs(System.Speed.x) > std::abs(System.Speed.y) ? System.Speed.x : System.Speed.y;
			const float EndRadius = Radius + std::sin(Angle) * Fastest;
			const glm::vec3 End(0.0f, std::cos(Angle) * Fastest, 0.0f);
			AddCircle(ToWorld(glm::vec3(0.0f)), Axes[0] * Radius, Axes[2] * Radius, false, OutLines);
			AddCircle(ToWorld(End), Axes[0] * EndRadius, Axes[2] * EndRadius, true, OutLines);
			for (const glm::vec3& Side : {glm::vec3(1.0f, 0.0f, 0.0f),
										  glm::vec3(0.0f, 0.0f, 1.0f),
										  glm::vec3(-1.0f, 0.0f, 0.0f),
										  glm::vec3(0.0f, 0.0f, -1.0f)})
			{
				OutLines.push_back({ToWorld(Side * Radius), ToWorld(End + Side * EndRadius), true});
			}
			break;
		}
		case EParticleShape::Sphere:
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				AddCircle(
					ToWorld(glm::vec3(0.0f)), Axes[Axis] * Radius, Axes[(Axis + 1) % 3] * Radius, false, OutLines);
			}
			break;
		case EParticleShape::Box:
			for (glm::length_t Axis = 0; Axis < 3; ++Axis)
			{
				// The four edges along this axis.
				for (const glm::vec2& Side :
					 {glm::vec2(-1.0f, -1.0f), glm::vec2(1.0f, -1.0f), glm::vec2(-1.0f, 1.0f), glm::vec2(1.0f, 1.0f)})
				{
					glm::vec3 Corner(1.0f);
					Corner[(Axis + 1) % 3] = Side.x;
					Corner[(Axis + 2) % 3] = Side.y;
					glm::vec3 Other = Corner;
					Other[Axis] = -1.0f;
					OutLines.push_back(
						{ToWorld(Corner * System.ShapeSize * 0.5f), ToWorld(Other * System.ShapeSize * 0.5f)});
				}
			}
			break;
	}
}
} // namespace

FImageData MakeEntityIcon(EEntityIcon Icon)
{
	constexpr uint32 Size = 64;
	// Pixels are softened over their own width.
	constexpr float PixelSize = 1.0f / static_cast<float>(Size);
	constexpr float EdgeWidth = 0.05f;
	const auto GetDistance = [Icon](const glm::vec2& Point)
	{
		switch (Icon)
		{
			case EEntityIcon::PointLight:
				return GetBulbDistance(Point);
			case EEntityIcon::SpotLight:
				return GetSpotDistance(Point);
			case EEntityIcon::DirectionalLight:
				return GetSunDistance(Point);
			case EEntityIcon::ParticleSystem:
				return GetParticlesDistance(Point);
			case EEntityIcon::Fog:
				return GetFogDistance(Point);
			case EEntityIcon::LevelStreaming:
				return GetStreamedLevelDistance(Point);
		}
		return 1.0f;
	};
	const auto GetCoverage = [](float Distance) { return glm::clamp(0.5f - Distance / PixelSize, 0.0f, 1.0f); };
	const auto ToByte = [](float Value) { return static_cast<uint8>(Value * 255.0f + 0.5f); };
	FImageData Image = FImageData::CreateSolid(Size, Size, FColor8{0, 0, 0, 0});
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			const float Distance = GetDistance((glm::vec2(X, Y) + 0.5f) * PixelSize);
			const uint8 White = ToByte(glm::mix(0.08f, 1.0f, GetCoverage(Distance)));
			const float Alpha = glm::mix(0.75f * GetCoverage(Distance - EdgeWidth), 1.0f, GetCoverage(Distance));
			Image.SetPixel(X, Y, FColor8{White, White, White, ToByte(Alpha)});
		}
	}
	return Image;
}

std::vector<FViewIcon> GetEntityIcons(const FScene& Scene, const std::array<FTextureId, NumEntityIcons>& Textures)
{
	std::vector<FViewIcon> Icons;
	const FRegistry& Registry = Scene.GetRegistry();
	const auto AddIcon = [&](FEntity Entity, const glm::vec3& Color, EEntityIcon Icon)
	{
		Icons.push_back(FViewIcon{Entity,
								  glm::vec3(Scene.GetWorldMatrix(Entity)[3]),
								  Textures[static_cast<size_t>(Icon)],
								  GetIconColor(Color)});
	};
	// One is enough for an entity with several of them.
	Registry.ForEach<FPointLightComponent>([&](FEntity Entity, const FPointLightComponent& Light)
										   { AddIcon(Entity, Light.Color, EEntityIcon::PointLight); });
	Registry.ForEach<FSpotLightComponent>(
		[&](FEntity Entity, const FSpotLightComponent& Light)
		{
			if (!Registry.HasComponent<FPointLightComponent>(Entity))
			{
				AddIcon(Entity, Light.Color, EEntityIcon::SpotLight);
			}
		});
	Registry.ForEach<FDirectionalLightComponent>(
		[&](FEntity Entity, const FDirectionalLightComponent& Light)
		{
			if (!Registry.HasComponent<FPointLightComponent>(Entity) &&
				!Registry.HasComponent<FSpotLightComponent>(Entity))
			{
				AddIcon(Entity, Light.Color, EEntityIcon::DirectionalLight);
			}
		});
	Registry.ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, const FParticleSystemComponent& System)
		{
			if (!Registry.HasComponent<FPointLightComponent>(Entity) &&
				!Registry.HasComponent<FSpotLightComponent>(Entity) &&
				!Registry.HasComponent<FDirectionalLightComponent>(Entity))
			{
				AddIcon(Entity, glm::vec3(System.StartColor), EEntityIcon::ParticleSystem);
			}
		});
	const auto HasIcon = [&Icons](FEntity Entity)
	{
		return std::any_of(
			Icons.begin(), Icons.end(), [Entity](const FViewIcon& Icon) { return Icon.Entity == Entity; });
	};
	Registry.ForEach<FFogComponent>(
		[&](FEntity Entity, const FFogComponent& Fog)
		{
			if (!HasIcon(Entity))
			{
				AddIcon(Entity, Fog.Color, EEntityIcon::Fog);
			}
		});
	Registry.ForEach<FLevelStreamingComponent>(
		[&](FEntity Entity, const FLevelStreamingComponent&)
		{
			if (!HasIcon(Entity))
			{
				AddIcon(Entity, glm::vec3(1.0f), EEntityIcon::LevelStreaming);
			}
		});
	return Icons;
}

std::vector<FWorldLine> GetEntityShape(const FScene& Scene, FEntity Entity)
{
	std::vector<FWorldLine> Lines;
	if (!Scene.GetRegistry().IsValid(Entity))
	{
		return Lines;
	}
	for (const FLocalLight& Light : GetLocalLights(Scene, Entity))
	{
		if (Light.bSpot)
		{
			AddCone(Light, Light.OuterAngle, false, Lines);
			AddCone(Light, Light.InnerAngle, true, Lines);
			continue;
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			AddCircle(Light.Position,
					  Light.Axes[Axis] * Light.Radius,
					  Light.Axes[(Axis + 1) % 3] * Light.Radius,
					  false,
					  Lines);
		}
	}
	if (Scene.GetRegistry().HasComponent<FDirectionalLightComponent>(Entity))
	{
		AddArrow(Scene.GetWorldMatrix(Entity), Lines);
	}
	if (const auto* const System = Scene.GetRegistry().FindComponent<FParticleSystemComponent>(Entity))
	{
		AddParticleShape(*System, Scene.GetWorldMatrix(Entity), Lines);
	}
	// A body of several colliders is shown as a whole.
	Scene.GetRegistry().ForEach<FColliderComponent>(
		[&](FEntity Each, const FColliderComponent& Collider)
		{
			if (Each == Entity ||
				(GetColliderRole(Scene, Each) != EColliderRole::OwnBody && FindBodyAbove(Scene, Each) == Entity))
			{
				AddColliderShape(Collider, Scene.GetWorldMatrix(Each), Lines);
			}
		});
	if (const auto* const Zone = Scene.GetRegistry().FindComponent<FReverbZoneComponent>(Entity))
	{
		AddBox(Zone->Size, Scene.GetWorldMatrix(Entity), false, Lines);
	}
	if (const auto* const NavMesh = Scene.GetRegistry().FindComponent<FNavMeshBoundsComponent>(Entity))
	{
		AddBox(NavMesh->Size, Scene.GetWorldMatrix(Entity), false, Lines);
	}
	const auto* const Streaming = Scene.GetRegistry().FindComponent<FLevelStreamingComponent>(Entity);
	if (Streaming != nullptr && Streaming->LoadDistance > 0.0f)
	{
		// The same whichever way the entity is turned or scaled.
		const glm::mat3 Axes(Streaming->LoadDistance);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			AddCircle(glm::vec3(Scene.GetWorldMatrix(Entity)[3]), Axes[Axis], Axes[(Axis + 1) % 3], Axis != 2, Lines);
		}
	}
	return Lines;
}

std::optional<std::array<glm::vec2, 2>>
ProjectLine(const FWorldLine& Line, const glm::mat4& ViewProjection, const glm::vec2& ScreenSize)
{
	const std::array<glm::vec4, 2> Ends = {ViewProjection * glm::vec4(Line.From, 1.0f),
										   ViewProjection * glm::vec4(Line.To, 1.0f)};
	// Clip space z is 0 at the near plane and grows from there. Written so that NaN fails.
	if (!(Ends[0].z > 0.0f || Ends[1].z > 0.0f))
	{
		return std::nullopt;
	}
	std::array<glm::vec2, 2> Pixels;
	for (size_t Index = 0; Index < Ends.size(); ++Index)
	{
		// An end behind the camera is moved along the line, to the near plane.
		const glm::vec4 End =
			Ends[Index].z > 0.0f ? Ends[Index] : glm::mix(Ends[0], Ends[1], Ends[0].z / (Ends[0].z - Ends[1].z));
		Pixels[Index] = glm::vec2(0.5f + 0.5f * End.x / End.w, 0.5f - 0.5f * End.y / End.w) * ScreenSize;
		if (!std::isfinite(Pixels[Index].x) || !std::isfinite(Pixels[Index].y))
		{
			return std::nullopt;
		}
	}
	return Pixels;
}
