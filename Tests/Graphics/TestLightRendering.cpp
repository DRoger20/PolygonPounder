#include "RenderFixture.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

// What point and spot lights look like (TestLocalLights.cpp has their maths): on a white wall of 40 m that faces a
// camera 10 m away from it, without any other light.

namespace
{
constexpr float CameraDistance = 10.0f;

struct FWall
{
	FRenderFixture& Fixture;
	FEntity Camera;
	FEntity Wall;

	explicit FWall(FRenderFixture& InFixture) : Fixture(InFixture)
	{
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		Camera = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, CameraDistance));
		Wall = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -0.5f), glm::vec3(40.0f, 40.0f, 1.0f), glm::vec4(1.0f));
	}

	template <typename ComponentType>
	ComponentType& Get(FEntity Entity) const
	{
		return Fixture.Scene.GetRegistry().GetComponent<ComponentType>(Entity);
	}

	template <typename LightType>
	FEntity AddLight(const glm::vec3& Position, float Intensity) const
	{
		const FEntity Entity = Fixture.Scene.CreateEntity("Light");
		LightType& Light = Fixture.Scene.GetRegistry().AddComponent<LightType>(Entity);
		Light.Intensity = Intensity;
		Light.AttenuationRadius = 30.0f;
		Get<FTransformComponent>(Entity).Position = Position;
		return Entity;
	}

	/** The pixel where a point of the wall is. */
	FPixel At(float X, float Y) const
	{
		const float PixelsPerMetre = 32.0f / (std::tan(glm::radians(30.0f)) * CameraDistance);
		const float Column = 32.0f + X * PixelsPerMetre;
		const float Row = 32.0f - Y * PixelsPerMetre;
		REQUIRE((Column >= 0.0f && Column < 64.0f && Row >= 0.0f && Row < 64.0f));
		return Fixture.At(static_cast<uint32>(Column), static_cast<uint32>(Row));
	}

	int32 Red(float X, float Y) const { return At(X, Y).R; }
};

/** How much the red of two images differs. */
struct FDifference
{
	int32 Largest = 0;
	/** The pixels where that is more than rounding. */
	int32 NumPixels = 0;
};

FDifference Compare(const std::vector<uint8>& A, const std::vector<uint8>& B)
{
	REQUIRE(A.size() == B.size());
	FDifference Difference;
	for (size_t Index = 0; Index < A.size(); Index += 4)
	{
		const int32 Between = std::abs(static_cast<int32>(A[Index]) - static_cast<int32>(B[Index]));
		Difference.Largest = std::max(Difference.Largest, Between);
		Difference.NumPixels += Between > 2 ? 1 : 0;
	}
	return Difference;
}
} // namespace

TEST_CASE("A point light is as bright as a directional one at 1 metre, and a fourth of that at 2")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	const FEntity Sun = Fixture.AddLight();
	Wall.Get<FDirectionalLightComponent>(Sun).Intensity = 0.6f;
	REQUIRE(Fixture.RenderAndRead());
	const int32 Expected = Wall.Red(0.0f, 0.0f);
	CHECK(Expected > 140);
	CHECK(Fixture.Renderer->GetStats().NumLocalLights == 0);
	Fixture.Scene.DestroyEntity(Sun);

	const FEntity Light = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 1.0f), 0.6f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(std::abs(Wall.Red(0.1f, 0.0f) - Expected) <= 6);
	CHECK(Fixture.Renderer->GetStats().NumLocalLights == 1);
	const int32 Beside = Wall.Red(2.0f, 0.0f);
	// Farther away and at an angle: 1 / 5 of the light, by the cosine 1 / sqrt(5).
	CHECK(std::abs(static_cast<float>(Beside) - static_cast<float>(Expected) * 0.0894f) <= 4.0f);

	Wall.Get<FTransformComponent>(Light).Position.z = 2.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(std::abs(Wall.Red(0.1f, 0.0f) - Expected / 4) <= 4);
	Wall.Get<FPointLightComponent>(Light).Intensity = 2.4f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(std::abs(Wall.Red(0.1f, 0.0f) - Expected) <= 6);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Lights reach as far as their radius, fade out before that, and have a colour")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	const FEntity Light = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 1.0f), 4.0f);
	FPointLightComponent& Settings = Wall.Get<FPointLightComponent>(Light);
	Settings.Color = glm::vec3(1.0f, 0.5f, 0.0f);
	REQUIRE(Fixture.RenderAndRead());
	const FPixel Orange = Wall.At(2.0f, 0.0f);
	CHECK(Orange.R > 60);
	CHECK(std::abs(Orange.G - Orange.R / 2) <= 3);
	CHECK(Orange.B == 0);
	CHECK(Wall.Red(-4.0f, 3.0f) > 0);

	Settings.AttenuationRadius = 3.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Wall.Red(0.0f, 0.0f) == 255);
	CHECK(Wall.Red(2.0f, 0.0f) < Orange.R * 3 / 4);
	CHECK(Wall.Red(2.0f, 0.0f) > 5);
	CHECK(Wall.Red(3.1f, 0.0f) == 0);
	CHECK(Wall.Red(0.0f, -3.1f) == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Spot lights light a cone along their -Z axis, with an edge between the two angles")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	// Circles of 2 m and 4 m around the middle.
	const FEntity Light = Wall.AddLight<FSpotLightComponent>(glm::vec3(0.0f, 0.0f, 4.0f), 14.0f);
	FSpotLightComponent& Settings = Wall.Get<FSpotLightComponent>(Light);
	Settings.InnerConeAngle = glm::degrees(std::atan(0.5f));
	Settings.OuterConeAngle = 45.0f;
	REQUIRE(Fixture.RenderAndRead());
	const FEntity Bulb = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 4.0f), 14.0f);
	Wall.Get<FSpotLightComponent>(Light).Intensity = 0.0f;
	const std::vector<uint8> SpotPixels = Fixture.Pixels;
	REQUIRE(Fixture.RenderAndRead());
	const std::vector<uint8> BulbPixels = Fixture.Pixels;
	const auto Look = [&](const std::vector<uint8>& Pixels, float X, float Y)
	{
		Fixture.Pixels = Pixels;
		return Wall.Red(X, Y);
	};
	for (const glm::vec2 Inside : {glm::vec2(0.0f), glm::vec2(1.7f, 0.0f), glm::vec2(0.0f, -1.7f), glm::vec2(-1.2f)})
	{
		CHECK(Look(SpotPixels, Inside.x, Inside.y) > 100);
		CHECK(std::abs(Look(SpotPixels, Inside.x, Inside.y) - Look(BulbPixels, Inside.x, Inside.y)) <= 1);
	}
	CHECK(Look(SpotPixels, 3.0f, 0.0f) < Look(BulbPixels, 3.0f, 0.0f) * 3 / 4);
	CHECK(Look(SpotPixels, 3.0f, 0.0f) > 5);
	CHECK(Look(SpotPixels, 0.0f, 4.2f) == 0);
	CHECK(Look(BulbPixels, 0.0f, 4.2f) > 30);

	// Turned a little to the left, the light goes there.
	Fixture.Scene.DestroyEntity(Bulb);
	Wall.Get<FSpotLightComponent>(Light).Intensity = 14.0f;
	Wall.Get<FTransformComponent>(Light).Rotation = glm::angleAxis(glm::radians(40.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Wall.Red(-3.4f, 0.0f) > 60);
	CHECK(Wall.Red(1.0f, 0.0f) == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Hundreds of lights add up, on blended surfaces too, each only where it shines")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	Wall.Get<FMeshRendererComponent>(Wall.Wall).AlphaMode = EAlphaMode::Blend;
	// A grid of 20 x 20 dim lights, half a metre apart, on the left half of the wall.
	for (int32 X = 0; X < 20; ++X)
	{
		for (int32 Y = 0; Y < 20; ++Y)
		{
			const glm::vec3 Position(-0.5f * static_cast<float>(X) - 1.5f, 0.5f * static_cast<float>(Y) - 4.75f, 1.0f);
			const FEntity Light = Wall.AddLight<FPointLightComponent>(Position, 0.12f);
			Wall.Get<FPointLightComponent>(Light).AttenuationRadius = 1.4f;
			Wall.Get<FPointLightComponent>(Light).bCastShadows = false;
		}
	}
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumLocalLights > 150);
	CHECK(Fixture.Renderer->GetStats().NumLightShadowFaces == 0);
	const int32 Middle = Wall.Red(-4.0f, 0.0f);
	CHECK(Middle > 40);
	CHECK(Middle < 250);
	CHECK(std::abs(Wall.Red(-3.0f, 2.0f) - Middle) <= 6);
	CHECK(std::abs(Wall.Red(-4.5f, -3.0f) - Middle) <= 6);
	CHECK(Wall.Red(0.0f, 0.0f) == 0);
	CHECK(Wall.Red(4.0f, 0.0f) == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("More lights than there is room for are reported once, and the rest are drawn")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	const FScopedLogCapture Log;
	SUBCASE("In the lists of what shines where")
	{
		// Each in all of the clusters, of which there are 3456.
		for (int32 Index = 0; Index < 350; ++Index)
		{
			const FEntity Light = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 5.0f), 0.05f);
			Wall.Get<FPointLightComponent>(Light).AttenuationRadius = 2000.0f;
			Wall.Get<FPointLightComponent>(Light).bCastShadows = false;
		}
		REQUIRE(Fixture.RenderAndRead());
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Log.Count("Too many point and spot lights") == 1);
	}
	SUBCASE("In the shadow maps")
	{
		// An atlas of 2, which has not even room for the six sides of one.
		Fixture.Renderer->SetShadowMapSize(1);
		Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 9.0f), 20.0f);
		Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 9.0f), 20.0f);
		REQUIRE(Fixture.RenderAndRead());
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Log.Count("no room for the shadows of") == 1);
	}
	CHECK(Wall.Red(0.0f, 0.0f) > 50);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("What is in the way of a point light casts a shadow, on every side of it")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f));
	const FEntity Light = Fixture.Scene.CreateEntity("Light");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.AddComponent<FPointLightComponent>(Light, FPointLightComponent{glm::vec3(1.0f), 30.0f, 40.0f});
	const FEntity Wall = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	const FEntity Blocker = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(0.6f), glm::vec4(1.0f));

	for (const glm::vec3 Way : {glm::vec3(1.0f, 0.0f, 0.0f),
								glm::vec3(-1.0f, 0.0f, 0.0f),
								glm::vec3(0.0f, 1.0f, 0.0f),
								glm::vec3(0.0f, -1.0f, 0.0f),
								glm::vec3(0.0f, 0.0f, 1.0f),
								glm::vec3(0.0f, 0.0f, -1.0f),
								glm::normalize(glm::vec3(1.0f, 1.0f, 1.0f)),
								glm::normalize(glm::vec3(-1.0f, 0.2f, 1.0f)),
								glm::normalize(glm::vec3(0.1f, -1.0f, -1.0f))})
	{
		CAPTURE(Way.x);
		CAPTURE(Way.y);
		CAPTURE(Way.z);
		// Seen along the way from beside the light, so that the blocker's shadow is not behind the blocker: the light
		// is to the right of the camera, the blocker 2 m ahead of the light, and the wall at 6 m.
		const glm::vec3 AnyUp = std::abs(Way.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
		const glm::quat Rotation = glm::quatLookAt(Way, AnyUp);
		const glm::vec3 Right = Rotation * glm::vec3(1.0f, 0.0f, 0.0f);
		Registry.GetComponent<FTransformComponent>(Camera).Rotation = Rotation;
		Registry.GetComponent<FTransformComponent>(Light).Position = Right * 1.5f;
		FTransformComponent& BlockerPlace = Registry.GetComponent<FTransformComponent>(Blocker);
		BlockerPlace.Position = Right * 1.5f + Way * 2.0f;
		BlockerPlace.Rotation = Rotation;
		FTransformComponent& WallPlace = Registry.GetComponent<FTransformComponent>(Wall);
		WallPlace.Position = Way * 6.5f;
		WallPlace.Rotation = Rotation;
		WallPlace.Scale = glm::vec3(30.0f, 30.0f, 1.0f);

		// 64 pixels show 6.93 m of the wall.
		const auto RedAt = [&Fixture](float X)
		{ return static_cast<int32>(Fixture.At(static_cast<uint32>(32.0f + X * 9.24f), 32).R); };
		REQUIRE(Fixture.RenderAndRead());
		// The shadow is 2 m wide, its middle 1.5 m to the right; the blocker itself is in front of 3.4 m and more.
		CHECK(RedAt(1.5f) == 0);
		CHECK(RedAt(0.9f) == 0);
		CHECK(RedAt(-0.2f) > 150);
		CHECK(RedAt(2.9f) > 150);
		CHECK(Fixture.Renderer->GetStats().NumLightShadowFaces >= 1);

		// Without shadows it goes through.
		Registry.GetComponent<FPointLightComponent>(Light).bCastShadows = false;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(RedAt(1.5f) > 150);
		CHECK(Fixture.Renderer->GetStats().NumLightShadowFaces == 0);
		Registry.GetComponent<FPointLightComponent>(Light).bCastShadows = true;
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Spot lights cast shadows, unless the light, the mesh, the surface or the renderer has none")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	const FEntity Light = Wall.AddLight<FSpotLightComponent>(glm::vec3(4.0f, 0.0f, 4.0f), 40.0f);
	Wall.Get<FSpotLightComponent>(Light).OuterConeAngle = 40.0f;
	// Towards the middle of the wall, past a box that is halfway there.
	Wall.Get<FTransformComponent>(Light).Rotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	const FEntity Box = Fixture.AddBox(glm::vec3(2.0f, 0.0f, 2.0f), glm::vec3(0.7f), glm::vec4(1.0f));
	const auto IsLit = [&]
	{
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Wall.Red(0.0f, 2.0f) > 100);
		return Wall.Red(0.0f, 0.0f) > 100;
	};
	CHECK_FALSE(IsLit());
	CHECK(Fixture.Renderer->GetStats().NumLightShadowFaces == 1);

	Wall.Get<FSpotLightComponent>(Light).bCastShadows = false;
	CHECK(IsLit());
	Wall.Get<FSpotLightComponent>(Light).bCastShadows = true;
	Wall.Get<FMeshRendererComponent>(Box).bCastShadows = false;
	CHECK(IsLit());
	Wall.Get<FMeshRendererComponent>(Box).bCastShadows = true;
	Wall.Get<FMeshRendererComponent>(Wall.Wall).bReceiveShadows = false;
	CHECK(IsLit());
	Wall.Get<FMeshRendererComponent>(Wall.Wall).bReceiveShadows = true;
	CHECK_FALSE(IsLit());

	REQUIRE(Fixture.Renderer->SetShadowMapSize(0));
	CHECK(IsLit());
	// Any size will do, though the atlas has one that is a power of two.
	REQUIRE(Fixture.Renderer->SetShadowMapSize(700));
	CHECK_FALSE(IsLit());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Surfaces do not shadow themselves: inside a room, shadows change nothing")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Camera = Fixture.AddCamera(glm::vec3(1.0f, 0.5f, 3.5f));
	// Six walls around 8 x 4 x 8 metres, which the light has different distances to, some at a fine angle.
	Fixture.AddBox(glm::vec3(0.0f, -2.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 2.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(-4.5f, 0.0f, 0.0f), glm::vec3(1.0f, 4.0f, 10.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(4.5f, 0.0f, 0.0f), glm::vec3(1.0f, 4.0f, 10.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, -4.5f), glm::vec3(8.0f, 4.0f, 1.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, 4.5f), glm::vec3(8.0f, 4.0f, 1.0f), glm::vec4(1.0f));
	const FEntity Light = Fixture.Scene.CreateEntity("Light");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	FPointLightComponent& Settings = Registry.AddComponent<FPointLightComponent>(Light);
	Settings.Intensity = 4.0f;
	Settings.AttenuationRadius = 15.0f;

	for (const float SourceRadius : {0.0f, 0.05f, 0.3f})
	{
		for (const glm::vec3 Place : {glm::vec3(0.0f), glm::vec3(-3.0f, 1.2f, -2.0f), glm::vec3(1.5f, -1.5f, 1.0f)})
		{
			for (const float Yaw : {0.0f, 100.0f, 220.0f})
			{
				CAPTURE(SourceRadius);
				CAPTURE(Place.x);
				CAPTURE(Yaw);
				Registry.GetComponent<FTransformComponent>(Light).Position = Place;
				Registry.GetComponent<FTransformComponent>(Camera).Rotation =
					glm::angleAxis(glm::radians(Yaw), glm::vec3(0.0f, 1.0f, 0.0f));
				Settings.SourceRadius = SourceRadius;
				Settings.bCastShadows = false;
				REQUIRE(Fixture.RenderAndRead());
				const std::vector<uint8> Without = Fixture.Pixels;
				Settings.bCastShadows = true;
				REQUIRE(Fixture.RenderAndRead());
				// Where two walls meet, a texel of the shadow map holds a bit of both.
				const FDifference Difference = Compare(Fixture.Pixels, Without);
				CHECK(Difference.NumPixels <= 30);
				CHECK(Difference.Largest <= 16);
			}
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The larger a light source, the softer its shadows")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	const FEntity Light = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 6.0f), 30.0f);
	// Half of the light is behind a board whose edge is in the middle, halfway to the wall, out of the camera's sight.
	Fixture.AddBox(glm::vec3(-10.0f, 0.0f, 3.0f), glm::vec3(20.0f, 20.0f, 0.02f), glm::vec4(1.0f));
	Wall.Get<FTransformComponent>(Wall.Camera).Position = glm::vec3(0.0f, 0.0f, 2.9f);
	const auto CountBetween = [&](float SourceRadius)
	{
		Wall.Get<FPointLightComponent>(Light).SourceRadius = SourceRadius;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.At(1, 32).R == 0);
		CHECK(Fixture.At(62, 32).R > 170);
		int32 Count = 0;
		for (uint32 X = 0; X < Size; ++X)
		{
			Count += Fixture.At(X, 32).R > 10 && Fixture.At(X, 32).R < 170 ? 1 : 0;
		}
		return Count;
	};
	const int32 Small = CountBetween(0.01f);
	const int32 Large = CountBetween(0.4f);
	CHECK(Small <= 3);
	// The board is halfway, so the edge of its shadow is as wide as the light source: 0.8 m of the 3.35 m in the image.
	CHECK(Large >= 9);
	CHECK(Large <= 16);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Cutout meshes let a light through their holes, and light far too bright is white, not black")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FWall Wall(Fixture);
	Wall.Get<FTransformComponent>(Wall.Camera).Position = glm::vec3(0.0f, 0.0f, 2.9f);
	const FEntity Light = Wall.AddLight<FPointLightComponent>(glm::vec3(0.0f, 0.0f, 6.0f), 30.0f);
	const FEntity Board = Fixture.AddBox(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(3.0f, 3.0f, 0.02f), glm::vec4(1.0f));
	FImageData Half = FImageData::CreateSolid(2, 1, FColor8{255, 255, 255, 255});
	Half.SetPixel(0, 0, FColor8{255, 255, 255, 0});
	Wall.Get<FMeshRendererComponent>(Board).TextureId = Fixture.Renderer->CreateTexture(Half, false, false);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.At(5, 32).R == 0);
	CHECK(Fixture.At(58, 32).R == 0);
	Wall.Get<FMeshRendererComponent>(Board).AlphaMode = EAlphaMode::Cutout;
	REQUIRE(Fixture.RenderAndRead());
	const bool bLeft = Fixture.At(5, 32).R > 150;
	const bool bRight = Fixture.At(58, 32).R > 150;
	CHECK(bLeft != bRight);

	Fixture.Renderer->SetTonemapSettings(FTonemapSettings{ETonemapper::ACES, 1.0f});
	Fixture.Scene.DestroyEntity(Board);
	Wall.Get<FTransformComponent>(Light).Position.z = 0.001f;
	Wall.Get<FPointLightComponent>(Light).Intensity = 1e12f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A view's work light shines on scenes without a light of their own, from wherever they are seen")
{
	FRenderFixture Fixture;
	if (!Fixture.Init())
	{
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());
		return;
	}
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 3.0f));
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	const auto GetMiddle = [&](bool bWorkLight)
	{
		FRenderView View;
		static_cast<FCameraView&>(View) = *Fixture.Scene.GetCameraView();
		View.bWorkLight = bWorkLight;
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
		REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
		Fixture.Device->EndOffscreenFrame();
		return static_cast<int32>(Fixture.Pixels[(Size / 2 * Size + Size / 2) * 4]);
	};
	const int32 Dark = GetMiddle(false);
	const int32 Lit = GetMiddle(true);
	CHECK(Lit > Dark + 40);

	// From behind it is as bright.
	FTransformComponent& Transform = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera);
	Transform.Position.z = -3.0f;
	Transform.Rotation = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(std::abs(GetMiddle(true) - Lit) <= 1);

	// A light of the scene's own is the only one, also if it shines elsewhere.
	const FEntity Sun = Fixture.AddLight();
	CHECK(GetMiddle(true) == GetMiddle(false));
	Fixture.Scene.DestroyEntity(Sun);
	CHECK(std::abs(GetMiddle(true) - Lit) <= 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
