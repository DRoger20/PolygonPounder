#include "Graphics/LightShadows.h"
#include "Graphics/LocalLights.h"

#include "Core/Scene.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

// The maths of point and spot lights and their shadows, without a graphics device. TestLightRendering.cpp looks at
// them.

namespace
{
constexpr float Aspect = 16.0f / 9.0f;
constexpr uint32 AtlasSize = 4096;

FCameraView LookFrom(const glm::vec3& Position, float YawDegrees = 0.0f)
{
	FCameraView View;
	View.CameraToWorld =
		glm::rotate(glm::translate(glm::mat4(1.0f), Position), glm::radians(YawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
	return View;
}

std::vector<FLocalLight> Gather(const FScene& Scene, const FCameraView& View = FCameraView())
{
	return GatherLocalLights(Scene, FFrustum(View.GetViewProjectionMatrix(Aspect)));
}

template <typename LightType>
LightType& AddLight(FScene& Scene, const glm::vec3& Position)
{
	const FEntity Entity = Scene.CreateEntity("Light");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = Position;
	return Scene.GetRegistry().AddComponent<LightType>(Entity);
}

FLocalLight MakePointLight(const glm::vec3& Position, float Radius)
{
	FScene Scene;
	AddLight<FPointLightComponent>(Scene, Position).AttenuationRadius = Radius;
	// From close enough to see it wherever it is.
	const std::vector<FLocalLight> Lights = Gather(Scene, LookFrom(Position + glm::vec3(0.0f, 0.0f, 1.0f)));
	REQUIRE(Lights.size() == 1);
	return Lights[0];
}

bool HasLight(const FLightClusters& Clusters, uint32 Cluster, uint32 Light)
{
	const auto First = Clusters.Lights.begin() + Clusters.Clusters[Cluster].x;
	const auto Last = First + Clusters.Clusters[Cluster].y;
	return std::find(First, Last, Light) != Last;
}

/** How often a light is in the clusters. */
int64 CountClusters(const FLightClusters& Clusters, uint32 Light)
{
	return std::count(Clusters.Lights.begin(), Clusters.Lights.end(), Light);
}
} // namespace

TEST_CASE("Lights come from their components, where their entities are, whatever the scale")
{
	FScene Scene;
	FPointLightComponent& Point = AddLight<FPointLightComponent>(Scene, glm::vec3(1.0f, 2.0f, -5.0f));
	Point.Color = glm::vec3(1.0f, 0.5f, 0.0f);
	Point.Intensity = 8.0f;
	Point.AttenuationRadius = 6.0f;
	Point.SourceRadius = 0.2f;
	const FEntity Entity = Scene.CreateEntity("Spot");
	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	Transform.Position = glm::vec3(0.0f, 0.0f, -4.0f);
	Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Transform.Scale = glm::vec3(3.0f, 0.5f, 2.0f);
	FSpotLightComponent& Spot = Scene.GetRegistry().AddComponent<FSpotLightComponent>(Entity);
	Spot.AttenuationRadius = 5.0f;
	Spot.InnerConeAngle = 10.0f;
	Spot.OuterConeAngle = 20.0f;
	Spot.bCastShadows = false;

	const std::vector<FLocalLight> Lights = Gather(Scene);
	REQUIRE(Lights.size() == 2);
	CHECK_FALSE(Lights[0].bSpot);
	CHECK(Lights[0].Position == glm::vec3(1.0f, 2.0f, -5.0f));
	CHECK(Lights[0].Color == glm::vec3(8.0f, 4.0f, 0.0f));
	CHECK(Lights[0].Radius == 6.0f);
	CHECK(Lights[0].BoundsRadius == 6.0f);
	CHECK(Lights[0].SourceRadius == 0.2f);
	CHECK(Lights[0].bCastShadows);

	CHECK(Lights[1].bSpot);
	CHECK(Lights[1].Radius == 5.0f);
	CHECK_FALSE(Lights[1].bCastShadows);
	// -Z turned by a quarter around Y is -X.
	CHECK(glm::distance(-Lights[1].Axes[2], glm::vec3(-1.0f, 0.0f, 0.0f)) < 1e-5f);
	CHECK(glm::determinant(Lights[1].Axes) == doctest::Approx(1.0f));
	CHECK(Lights[1].InnerAngle == doctest::Approx(glm::radians(10.0f)));
	CHECK(Lights[1].OuterAngle == doctest::Approx(glm::radians(20.0f)));
}

TEST_CASE("The ball around a spot light holds its whole cone, narrow or wide, and is no larger than it needs to be")
{
	for (const float Angle : {5.0f, 30.0f, 45.0f, 60.0f, 80.0f})
	{
		CAPTURE(Angle);
		FScene Scene;
		FSpotLightComponent& Spot = AddLight<FSpotLightComponent>(Scene, glm::vec3(0.0f, 0.0f, -1.0f));
		Spot.OuterConeAngle = Angle;
		Spot.AttenuationRadius = 10.0f;
		const std::vector<FLocalLight> Lights = Gather(Scene);
		REQUIRE(Lights.size() == 1);
		const FLocalLight& Light = Lights[0];
		const float Radians = glm::radians(Angle);
		float Farthest = 0.0f;
		for (const float Part : {0.0f, 0.5f, 1.0f})
		{
			const glm::vec3 Direction(std::sin(Radians * Part), 0.0f, -std::cos(Radians * Part));
			const float ToEnd = glm::distance(Light.BoundsCenter, Light.Position + Direction * 10.0f);
			Farthest = std::max(Farthest, ToEnd);
		}
		Farthest = std::max(Farthest, glm::distance(Light.BoundsCenter, Light.Position));
		CHECK(Farthest == doctest::Approx(Light.BoundsRadius).epsilon(0.001));
		CHECK(Light.BoundsRadius <= 10.0f);
	}
}

TEST_CASE("Lights that shine on nothing in the image, or not at all, are left out")
{
	FScene Scene;
	AddLight<FPointLightComponent>(Scene, glm::vec3(0.0f, 0.0f, 20.0f));
	CHECK(Gather(Scene).empty());
	// Behind the camera, but what it shines on is in front of it.
	AddLight<FPointLightComponent>(Scene, glm::vec3(0.0f, 0.0f, 5.0f));
	CHECK(Gather(Scene).size() == 1);
	// A cone there that points the other way.
	const FEntity Away = Scene.CreateEntity("Away");
	FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Away);
	Transform.Position = glm::vec3(0.0f, 0.0f, 5.0f);
	Scene.GetRegistry().AddComponent<FSpotLightComponent>(Away);
	CHECK(Gather(Scene).size() == 2);
	Transform.Rotation = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(Gather(Scene).size() == 1);

	const glm::vec3 InFront(0.0f, 0.0f, -5.0f);
	const float NaN = std::numeric_limits<float>::quiet_NaN();
	const float Infinity = std::numeric_limits<float>::infinity();
	AddLight<FPointLightComponent>(Scene, InFront).Intensity = 0.0f;
	AddLight<FPointLightComponent>(Scene, InFront).Intensity = -1.0f;
	AddLight<FPointLightComponent>(Scene, InFront).Intensity = Infinity;
	AddLight<FPointLightComponent>(Scene, InFront).Color = glm::vec3(0.0f);
	AddLight<FPointLightComponent>(Scene, InFront).AttenuationRadius = 0.0f;
	AddLight<FPointLightComponent>(Scene, InFront).AttenuationRadius = NaN;
	AddLight<FPointLightComponent>(Scene, InFront).AttenuationRadius = Infinity;
	AddLight<FPointLightComponent>(Scene, glm::vec3(NaN));
	AddLight<FSpotLightComponent>(Scene, InFront).OuterConeAngle = NaN;
	CHECK(Gather(Scene).size() == 1);
	// A cone that is no cone is made one.
	AddLight<FSpotLightComponent>(Scene, InFront).OuterConeAngle = 200.0f;
	AddLight<FSpotLightComponent>(Scene, InFront).OuterConeAngle = -5.0f;
	const std::vector<FLocalLight> Lights = Gather(Scene);
	REQUIRE(Lights.size() == 3);
	CHECK(Lights[1].OuterAngle == doctest::Approx(glm::radians(80.0f)));
	for (const FLocalLight& Light : Lights)
	{
		CHECK((!Light.bSpot || (Light.InnerAngle >= 0.0f && Light.InnerAngle < Light.OuterAngle)));
	}
}

TEST_CASE("Every point that a light reaches is in a cluster that has the light")
{
	std::mt19937 Random(7);
	const auto Between = [&Random](float Min, float Max)
	{ return Min + (Max - Min) * static_cast<float>(Random() % 10001) / 10000.0f; };
	for (const float Scale : {1.0f, 0.5f})
	{
		FCameraView View = LookFrom(glm::vec3(20.0f, 3.0f, -7.0f), 130.0f);
		View.CameraToWorld = glm::scale(View.CameraToWorld, glm::vec3(Scale));
		std::vector<FLocalLight> Lights;
		for (int32 Index = 0; Index < 60; ++Index)
		{
			const glm::vec4 Place(Between(-40.0f, 40.0f), Between(-20.0f, 20.0f), Between(-120.0f, 5.0f), 1.0f);
			Lights.push_back(MakePointLight(glm::vec3(View.CameraToWorld * Place), Between(0.2f, 15.0f)));
		}
		const FLightClusters Clusters = MakeLightClusters(View, Aspect, Lights);
		REQUIRE(Clusters.Clusters.size() == FLightClusters::CountX * FLightClusters::CountY * FLightClusters::CountZ);
		CHECK(Clusters.bComplete);

		const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(Aspect);
		uint32 NumReached = 0;
		uint32 NumMissing = 0;
		for (int32 Index = 0; Index < 40000; ++Index)
		{
			const uint32 Light = static_cast<uint32>(Random() % Lights.size());
			const glm::vec3 Offset(Between(-1.0f, 1.0f), Between(-1.0f, 1.0f), Between(-1.0f, 1.0f));
			if (glm::length(Offset) > 1.0f)
			{
				continue;
			}
			const glm::vec4 Clip =
				ViewProjection * glm::vec4(Lights[Light].Position + Offset * Lights[Light].Radius, 1.0f);
			const glm::vec3 Ndc = glm::vec3(Clip) / Clip.w;
			if (Clip.w <= 0.0f || std::abs(Ndc.x) > 1.0f || std::abs(Ndc.y) > 1.0f || Ndc.z < 0.0f || Ndc.z > 1.0f)
			{
				continue;
			}
			++NumReached;
			const uint32 Cluster = Clusters.GetCluster(glm::vec2(Ndc.x * 0.5f + 0.5f, 0.5f - Ndc.y * 0.5f), Clip.w);
			NumMissing += HasLight(Clusters, Cluster, Light) ? 0u : 1u;
		}
		CHECK(NumReached > 5000);
		CHECK(NumMissing == 0);
	}
}

TEST_CASE("Lights are only in the clusters near them")
{
	const std::vector<FLocalLight> Lights = {MakePointLight(glm::vec3(0.0f, 0.0f, -20.0f), 1.0f),
											 MakePointLight(glm::vec3(-15.0f, 0.0f, -20.0f), 1.0f),
											 MakePointLight(glm::vec3(0.0f, 0.0f, -100.0f), 1.0f),
											 MakePointLight(glm::vec3(0.0f), 200.0f)};
	const FLightClusters Clusters = MakeLightClusters(FCameraView(), Aspect, Lights);
	CHECK(CountClusters(Clusters, 0) > 0);
	CHECK(CountClusters(Clusters, 0) <= 12);
	CHECK(CountClusters(Clusters, 1) <= 12);
	CHECK(CountClusters(Clusters, 2) <= 12);
	// Around the camera, and as far as the clusters go: all but some in the corners of the last slice.
	CHECK(CountClusters(Clusters, 3) > static_cast<int64>(Clusters.Clusters.size()) * 95 / 100);

	const uint32 Middle = Clusters.GetCluster(glm::vec2(0.5f), 20.0f);
	CHECK(HasLight(Clusters, Middle, 0));
	CHECK_FALSE(HasLight(Clusters, Middle, 1));
	CHECK_FALSE(HasLight(Clusters, Middle, 2));
	// The left of the image is X = 0, and its top Y = 0.
	CHECK(HasLight(Clusters, Clusters.GetCluster(glm::vec2(0.5f - 0.5f * 15.0f / (20.0f * 1.0264f), 0.5f), 20.0f), 1));
	const std::vector<FLocalLight> Above = {MakePointLight(glm::vec3(0.0f, 8.0f, -20.0f), 0.5f)};
	const FLightClusters ClustersAbove = MakeLightClusters(FCameraView(), Aspect, Above);
	CHECK(HasLight(ClustersAbove, ClustersAbove.GetCluster(glm::vec2(0.5f, 0.15f), 20.0f), 0));
	CHECK_FALSE(HasLight(ClustersAbove, ClustersAbove.GetCluster(glm::vec2(0.5f, 0.85f), 20.0f), 0));
}

TEST_CASE("Views without lights and with far too many have usable clusters")
{
	const FLightClusters Empty = MakeLightClusters(FCameraView(), Aspect, {});
	CHECK(Empty.Lights.empty());
	CHECK(Empty.Clusters == std::vector<glm::uvec2>(Empty.Clusters.size(), glm::uvec2(0)));

	const std::vector<FLocalLight> Everywhere(400, MakePointLight(glm::vec3(0.0f), 2000.0f));
	const FLightClusters Full = MakeLightClusters(FCameraView(), Aspect, Everywhere);
	CHECK_FALSE(Full.bComplete);
	CHECK(Full.Lights.size() == FLightClusters::MaxEntries);
	CHECK(std::all_of(Full.Clusters.begin(),
					  Full.Clusters.end(),
					  [&Full](const glm::uvec2& Cluster) { return Cluster.x + Cluster.y <= Full.Lights.size(); }));
	CHECK(std::all_of(Full.Lights.begin(), Full.Lights.end(), [](uint32 Light) { return Light < 400; }));
}

TEST_CASE("The six images of a point light's shadows show all that is around it")
{
	const std::vector<FLocalLight> Lights = {MakePointLight(glm::vec3(3.0f, 1.0f, -4.0f), 8.0f)};
	// The camera is in the light, so it needs all of them.
	const FLightShadows Shadows = FitLightShadows(LookFrom(glm::vec3(3.0f, 1.0f, -3.0f)), Aspect, Lights, AtlasSize);
	REQUIRE(Shadows.FirstFaces == std::vector<uint32>{0});
	REQUIRE(Shadows.Faces.size() == 6);
	CHECK(Shadows.NumWithoutRoom == 0);
	const std::vector<glm::vec3> Ways = {glm::vec3(1.0f, 0.0f, 0.0f),
										 glm::vec3(-1.0f, 0.0f, 0.0f),
										 glm::vec3(0.0f, 1.0f, 0.0f),
										 glm::vec3(0.0f, -1.0f, 0.0f),
										 glm::vec3(0.0f, 0.0f, 1.0f),
										 glm::vec3(0.0f, 0.0f, -1.0f)};
	for (size_t Index = 0; Index < 6; ++Index)
	{
		CAPTURE(Index);
		const FShadowFace& Face = Shadows.Faces[Index];
		CHECK(-Face.Axes[2] == Ways[Index]);
		CHECK(glm::determinant(Face.Axes) == doctest::Approx(1.0f));
		const auto Project = [&](const glm::vec3& Offset)
		{
			const glm::vec4 Clip = Face.ViewProjection * glm::vec4(Lights[0].Position + Offset, 1.0f);
			return glm::vec3(Clip) / Clip.w;
		};
		CHECK(Project(Ways[Index] * Face.Near).z == doctest::Approx(0.0f));
		CHECK(Project(Ways[Index] * 8.0f).z == doctest::Approx(1.0f));
		// The corner between three faces is in all of them, a little away from the edge.
		const glm::vec3 Corner = Project((Ways[Index] + Face.Axes[0] + Face.Axes[1]) * 4.0f);
		CHECK(Corner.x == doctest::Approx(1.0f - 4.0f / static_cast<float>(Face.Size)));
		CHECK(Corner.y == doctest::Approx(1.0f - 4.0f / static_cast<float>(Face.Size)));
	}
}

TEST_CASE("Lights share the shadow atlas: the larger in the image, the larger there, and none in another's place")
{
	std::vector<FLocalLight> Lights;
	for (int32 Index = 0; Index < 30; ++Index)
	{
		const float Distance = 3.0f + static_cast<float>(Index) * 6.0f;
		Lights.push_back(MakePointLight(glm::vec3(0.0f, 0.0f, -Distance), 5.0f));
	}
	Lights[4].bCastShadows = false;
	const FLightShadows Shadows = FitLightShadows(FCameraView(), Aspect, Lights, AtlasSize);
	CHECK(Shadows.NumWithoutRoom == 0);
	REQUIRE(Shadows.FirstFaces.size() == Lights.size());
	CHECK(Shadows.FirstFaces[4] == FLightShadows::NoFaces);
	CHECK(Shadows.Faces.size() == 29 * 6);

	const auto GetSize = [&](size_t Light)
	{
		uint32 Largest = 0;
		for (uint32 Face = 0; Face < 6; ++Face)
		{
			Largest = std::max(Largest, Shadows.Faces[Shadows.FirstFaces[Light] + Face].Size);
		}
		return Largest;
	};
	CHECK(GetSize(0) == AtlasSize / 4);
	CHECK(GetSize(29) < GetSize(0));
	for (size_t Index = 5; Index + 1 < Lights.size(); ++Index)
	{
		CHECK(GetSize(Index + 1) <= GetSize(Index));
	}

	uint32 NumOverlaps = 0;
	for (size_t A = 0; A < Shadows.Faces.size(); ++A)
	{
		const FShadowFace& First = Shadows.Faces[A];
		CHECK((First.Corner.x + First.Size <= AtlasSize && First.Corner.y + First.Size <= AtlasSize));
		for (size_t B = A + 1; B < Shadows.Faces.size(); ++B)
		{
			const FShadowFace& Second = Shadows.Faces[B];
			const bool bApart =
				First.Corner.x + First.Size <= Second.Corner.x || Second.Corner.x + Second.Size <= First.Corner.x ||
				First.Corner.y + First.Size <= Second.Corner.y || Second.Corner.y + Second.Size <= First.Corner.y;
			NumOverlaps += First.Size > 0 && Second.Size > 0 && !bApart ? 1u : 0u;
		}
	}
	CHECK(NumOverlaps == 0);
}

TEST_CASE("An atlas that is too small gives the lights smaller squares, and then none to the least important")
{
	std::vector<FLocalLight> Lights;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Lights.push_back(MakePointLight(glm::vec3(0.0f, 0.0f, -8.0f - static_cast<float>(Index)), 20.0f));
	}
	const FLightShadows Shadows = FitLightShadows(FCameraView(), Aspect, Lights, 256);
	// 256 squares of 16 pixels.
	CHECK(Shadows.NumWithoutRoom > 0);
	CHECK(Shadows.NumWithoutRoom < 100);
	CHECK(Shadows.FirstFaces[0] != FLightShadows::NoFaces);
	CHECK(Shadows.FirstFaces[99] == FLightShadows::NoFaces);
	uint64 Area = 0;
	for (const FShadowFace& Face : Shadows.Faces)
	{
		CHECK((Face.Size == 0 || Face.Size == 16));
		Area += static_cast<uint64>(Face.Size) * Face.Size;
	}
	CHECK(Area <= 256u * 256u);
	CHECK(Area > 256u * 200u);

	const FLightShadows None = FitLightShadows(FCameraView(), Aspect, Lights, 1);
	CHECK(None.NumWithoutRoom == 100);
	CHECK(None.Faces.empty());
}

TEST_CASE("Only the sides of a light that the camera sees are drawn, with what is in the way there")
{
	// Far in front of the camera and to the left: the light's right side, below the camera's edge, is in the image.
	const std::vector<FLocalLight> Lights = {MakePointLight(glm::vec3(-19.0f, 0.0f, -10.0f), 10.0f)};
	FLightShadows Shadows = FitLightShadows(FCameraView(), Aspect, Lights, AtlasSize);
	REQUIRE(Shadows.Faces.size() == 6);
	CHECK(Shadows.Faces[0].Size > 0);
	CHECK(Shadows.Faces[1].Size == 0);

	const auto MakeMesh = [](const glm::vec3& Center, float Scale = 1.0f)
	{
		return FShadowMesh{FBounds{glm::vec3(-0.5f), glm::vec3(0.5f)},
						   glm::scale(glm::translate(glm::mat4(1.0f), Center), glm::vec3(Scale))};
	};
	std::vector<FShadowMesh> Meshes = {MakeMesh(glm::vec3(-15.0f, 0.0f, -10.0f)),
									   MakeMesh(glm::vec3(-5.0f, 0.0f, -10.0f)),		// too far away
									   MakeMesh(glm::vec3(-23.0f, 0.0f, -10.0f)),		// on the other side
									   MakeMesh(glm::vec3(-14.0f, 0.0f, -10.0f)),		// casts none
									   MakeMesh(glm::vec3(-19.0f, 0.0f, -10.0f)),		// around the light
									   MakeMesh(glm::vec3(-5.0f, 0.0f, -10.0f), 9.0f)}; // reaches into it
	Meshes[3].bCastsShadow = false;
	FindShadowCasters(Lights, Meshes, Shadows);
	CHECK(Shadows.Faces[0].Casters == std::vector<uint32>{0, 4, 5});
	CHECK(Shadows.Faces[1].Casters.empty());
}

TEST_CASE("A spot light has one image, as wide as its cone")
{
	FScene Scene;
	FSpotLightComponent& Spot = AddLight<FSpotLightComponent>(Scene, glm::vec3(0.0f, 0.0f, 1.0f));
	Spot.OuterConeAngle = 30.0f;
	Spot.SourceRadius = 0.5f;
	const std::vector<FLocalLight> Lights = Gather(Scene);
	const FLightShadows Shadows = FitLightShadows(FCameraView(), Aspect, Lights, AtlasSize);
	REQUIRE(Shadows.Faces.size() == 1);
	const FShadowFace& Face = Shadows.Faces[0];
	CHECK(Face.Size == AtlasSize / 4);
	// Nothing within what shines is in its way.
	CHECK(Face.Near == 0.5f);
	const glm::vec4 Edge = Face.ViewProjection * glm::vec4(std::tan(glm::radians(30.0f)) * 5.0f, 0.0f, -4.0f, 1.0f);
	CHECK(Edge.x / Edge.w == doctest::Approx(1.0f - 4.0f / static_cast<float>(Face.Size)));
}
