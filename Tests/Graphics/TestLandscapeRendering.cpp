#include "RenderFixture.h"

#include "Core/LandscapeTools.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <functional>

// The ground of landscapes as it is drawn: its layers, its light, its simpler tiles far away, and that all the passes
// that draw meshes draw it too. Tests/TestLandscape.cpp has its data.

namespace
{
glm::quat Turn(float Degrees, const glm::vec3& Axis)
{
	return glm::angleAxis(glm::radians(Degrees), glm::normalize(Axis));
}

std::shared_ptr<const FLandscape> MakeGround(const FLandscapeSize& GroundSize,
											 const std::function<float(float X, float Z)>& GetHeight,
											 const std::function<glm::u8vec4(float X, float Z)>& GetLayers = {})
{
	const std::shared_ptr<const FLandscape> Flat = FLandscape::MakeFlat(GroundSize);
	FLandscapePatch Patch = Flat->Read(glm::ivec2(0), Flat->GetNumSamples());
	for (int32 Z = 0; Z < Patch.Count.y; ++Z)
	{
		for (int32 X = 0; X < Patch.Count.x; ++X)
		{
			const glm::vec2 Place = Flat->GetPlace(X, Z);
			Patch.Heights[Patch.GetIndex(X, Z)] = GetHeight(Place.x, Place.y);
			if (GetLayers)
			{
				Patch.Layers[Patch.GetIndex(X, Z)] = GetLayers(Place.x, Place.y);
			}
		}
	}
	return Flat->With(Patch);
}

float GetFlat(float, float)
{
	return 0.0f;
}

/** A landscape in white ambient light without a sun, seen from straight above unless the test says otherwise. */
struct FLandscapeFixture
{
	FRenderFixture& Render;
	FEntity Camera;
	FEntity Ground;

	FLandscapeFixture(FRenderFixture& InRender, std::shared_ptr<const FLandscape> Landscape) : Render(InRender)
	{
		Render.Renderer->SetAmbientColor(glm::vec3(1.0f));
		FAmbientOcclusionSettings NoOcclusion;
		NoOcclusion.bEnabled = false;
		Render.Renderer->SetAmbientOcclusionSettings(NoOcclusion);
		Camera = Render.AddCamera(glm::vec3(0.0f, 40.0f, 0.0f));
		GetTransform(Camera).Rotation = Turn(-90.0f, glm::vec3(1.0f, 0.0f, 0.0f));
		Ground = Render.Scene.CreateEntity("Ground");
		FLandscapeComponent& Component = Render.Scene.GetRegistry().AddComponent<FLandscapeComponent>(Ground);
		Component.LandscapeId = Render.Renderer->GetLandscapes().Add(std::move(Landscape));
		Component.Layers[0].Color = glm::vec3(0.2f, 0.4f, 0.1f);
		Component.Layers[1].Color = glm::vec3(0.8f, 0.1f, 0.1f);
		Component.Layers[2].Color = glm::vec3(0.1f, 0.1f, 0.9f);
	}

	FTransformComponent& GetTransform(FEntity Entity) const
	{
		return Render.Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}
	FLandscapeComponent& GetLandscape() const
	{
		return Render.Scene.GetRegistry().GetComponent<FLandscapeComponent>(Ground);
	}

	void Look(const glm::vec3& From, float PitchDegrees, float YawDegrees = 0.0f) const
	{
		GetTransform(Camera).Position = From;
		GetTransform(Camera).Rotation =
			Turn(YawDegrees, glm::vec3(0.0f, 1.0f, 0.0f)) * Turn(PitchDegrees, glm::vec3(1.0f, 0.0f, 0.0f));
	}
};

bool IsNear(const FPixel& A, const FPixel& B, int32 Tolerance = 2)
{
	return std::abs(static_cast<int32>(A.R) - static_cast<int32>(B.R)) <= Tolerance &&
		   std::abs(static_cast<int32>(A.G) - static_cast<int32>(B.G)) <= Tolerance &&
		   std::abs(static_cast<int32>(A.B) - static_cast<int32>(B.B)) <= Tolerance;
}

/** How many pixels are the sky's. */
uint32 CountClear(const FRenderFixture& Render)
{
	uint32 Count = 0;
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			const FPixel Pixel = Render.At(X, Y);
			Count += Pixel.R == ClearR && Pixel.G == ClearG && Pixel.B == ClearB ? 1 : 0;
		}
	}
	return Count;
}
} // namespace

TEST_CASE("Flat ground looks like a mesh of its colour, also where its tiles meet")
{
	REQUIRE_RENDER_FIXTURE(Render);
	FLandscapeFixture Fixture(Render, FLandscape::MakeFlat({2, 2, 0.5f}));
	const FEntity Light = Render.AddLight();
	Fixture.GetTransform(Light).Rotation = Turn(-50.0f, glm::vec3(1.0f, 0.2f, 0.0f));
	Fixture.GetLandscape().Layers[0].Roughness = 0.5f;
	REQUIRE(Render.RenderAndRead());
	const std::vector<uint8> Ground = Render.Pixels;
	CHECK(CountClear(Render) == 0);

	Render.Scene.DestroyEntity(Fixture.Ground);
	const FEntity Box =
		Render.AddBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(64.0f, 1.0f, 64.0f), glm::vec4(0.2f, 0.4f, 0.1f, 1.0f));
	Render.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box).Roughness = 0.5f;
	REQUIRE(Render.RenderAndRead());
	bool bSame = true;
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			bSame = bSame && IsNear(GetPixel(Ground, Size, X, Y), Render.At(X, Y), 3);
		}
	}
	CHECK(bSame);
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Ground is mixed of its layers, each with its colour and texture")
{
	REQUIRE_RENDER_FIXTURE(Render);
	// The second layer where X is above 2, the third where Z is above 2, in tiles of 32 m.
	const auto GetLayers = [](float X, float Z)
	{
		return Z > 2.0f ? glm::u8vec4(0, 0, 255, 0)
						: (X > 2.0f ? glm::u8vec4(0, 255, 0, 0) : glm::u8vec4(255, 0, 0, 0));
	};
	FLandscapeFixture Fixture(Render, MakeGround({2, 2, 0.5f}, GetFlat, GetLayers));
	REQUIRE(Render.RenderAndRead());
	// The camera sees 46 m: +X is to the right, +Z down.
	const FPixel First = Render.At(20, 20);
	const FPixel Second = Render.At(44, 20);
	const FPixel Third = Render.At(20, 44);
	CHECK(First.G > First.R);
	CHECK(First.G > First.B);
	CHECK(Second.R > 3 * Second.G);
	CHECK(Third.B > 3 * Third.R);
	CHECK(IsNear(Render.At(50, 50), Third));

	// A texture of 16 m: its left half is black, and its top, towards -Z, has no red.
	FImageData Image = FImageData::CreateSolid(64, 64, FColor8{255, 255, 255, 255});
	for (uint32 Y = 0; Y < 64; ++Y)
	{
		for (uint32 X = 0; X < 64; ++X)
		{
			Image.SetPixel(X,
						   Y,
						   X < 32 ? FColor8{0, 0, 0, 255}
								  : (Y < 32 ? FColor8{0, 255, 255, 255} : FColor8{255, 255, 255, 255}));
		}
	}
	FLandscapeLayer& Layer = Fixture.GetLandscape().Layers[0];
	Layer.Color = glm::vec3(0.5f);
	Layer.TextureId = Render.Renderer->CreateTexture(Image);
	Layer.TextureSize = 16.0f;
	REQUIRE(Render.RenderAndRead());
	// A metre is 1.39 pixels. Textures begin at the middle of the landscape.
	const auto AtPlace = [&](float X, float Z)
	{
		const float PixelsPerMetre = 32.0f / (40.0f * std::tan(glm::radians(30.0f)));
		return Render.At(static_cast<uint32>(32.0f + X * PixelsPerMetre),
						 static_cast<uint32>(32.0f + Z * PixelsPerMetre));
	};
	CHECK(AtPlace(-12.0f, -4.0f).G < 8);
	CHECK(AtPlace(-4.0f, -12.0f).G > 60);
	CHECK(AtPlace(-4.0f, -12.0f).R < 8);
	CHECK(AtPlace(-4.0f, -4.0f).R > 60);
	CHECK(AtPlace(-12.0f, -12.0f).G < 8);
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Slopes and normal maps catch the light that comes from their side")
{
	REQUIRE_RENDER_FIXTURE(Render);
	FLandscapeFixture Fixture(Render, MakeGround({2, 2, 0.5f}, [](float X, float) { return 0.5f * std::abs(X); }));
	Render.Renderer->SetAmbientColor(glm::vec3(0.0f));
	// The light travels towards +X and down, so it meets the slope that rises towards +X.
	const FEntity Light = Render.AddLight();
	Render.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Light).bCastShadows = false;
	Fixture.GetTransform(Light).Rotation =
		Turn(-90.0f, glm::vec3(0.0f, 1.0f, 0.0f)) * Turn(-60.0f, glm::vec3(1.0f, 0.0f, 0.0f));
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.At(48, 32).G > Render.At(16, 32).G + 15);

	// On flat ground, a normal map that leans everything towards -X does the same as the slope.
	Render.Renderer->GetLandscapes().Replace(Fixture.GetLandscape().LandscapeId, FLandscape::MakeFlat({2, 2, 0.5f}));
	REQUIRE(Render.RenderAndRead());
	const FPixel Flat = Render.At(32, 32);
	FLandscapeLayer& Layer = Fixture.GetLandscape().Layers[0];
	Layer.NormalTextureId =
		Render.Renderer->CreateTexture(FImageData::CreateSolid(4, 4, FColor8{70, 128, 240, 255}), false, false);
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.At(32, 32).G > Flat.G + 5);
	Layer.NormalTextureId =
		Render.Renderer->CreateTexture(FImageData::CreateSolid(4, 4, FColor8{186, 128, 240, 255}), false, false);
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.At(32, 32).G + 5 < Flat.G);
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Ground far away has fewer triangles, and no gaps between its tiles")
{
	REQUIRE_RENDER_FIXTURE(Render);
	const auto GetHeight = [](float X, float Z)
	{ return 8.0f * std::sin(X * 0.05f) * std::cos(Z * 0.07f) + 0.4f * std::sin(X * 0.9f + Z * 0.7f); };
	FLandscapeFixture Fixture(Render, MakeGround({16, 16, 1.0f}, GetHeight));
	Render.Renderer->SetAntiAliasing(1);
	uint64 LastTriangles = std::numeric_limits<uint64>::max();
	for (const float Height : {30.0f, 120.0f, 400.0f})
	{
		CAPTURE(Height);
		Fixture.Look(glm::vec3(0.0f, Height, 0.0f), -90.0f);
		REQUIRE(Render.RenderAndRead());
		CHECK(CountClear(Render) == 0);
		const FRenderStats& Stats = Render.Renderer->GetStats();
		const uint64 PerTile = Stats.NumTriangles / Stats.NumVisibleMeshes;
		CHECK(PerTile < LastTriangles);
		LastTriangles = PerTile;
	}
	// Near tiles beside far ones, along the ground.
	for (int32 Yaw = 0; Yaw < 360; Yaw += 40)
	{
		CAPTURE(Yaw);
		Fixture.Look(glm::vec3(0.0f, 25.0f, 0.0f), -35.0f, static_cast<float>(Yaw));
		REQUIRE(Render.RenderAndRead());
		CHECK(CountClear(Render) == 0);
	}
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Hills hide what is behind them and cast shadows")
{
	REQUIRE_RENDER_FIXTURE(Render);
	// A ridge along X at Z = -60, 30 m high.
	const auto GetHeight = [](float, float Z) { return 30.0f * std::exp(-(Z + 60.0f) * (Z + 60.0f) / 400.0f); };
	FLandscapeFixture Fixture(Render, MakeGround({4, 6, 1.0f}, GetHeight));
	Render.Renderer->SetAntiAliasing(1);
	Fixture.Look(glm::vec3(0.0f, 12.0f, 0.0f), 0.0f);
	// Behind the ridge, but for the last one, which is higher than it.
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Render.AddBox(glm::vec3(static_cast<float>(Index - 15) * 3.0f, 2.0f, -130.0f),
					  glm::vec3(2.0f, Index == 15 ? 250.0f : 4.0f, 2.0f),
					  glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	}
	REQUIRE(Render.RenderAndRead());
	const std::vector<uint8> WithCulling = Render.Pixels;
	CHECK(Render.Renderer->GetStats().NumHiddenMeshes >= 29);
	Render.Renderer->SetOcclusionCulling(false);
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.Renderer->GetStats().NumHiddenMeshes == 0);
	CHECK(Render.Pixels == WithCulling);

	// Seen from above, with the sun low behind the ridge: what is in front of it is dark.
	Render.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Light = Render.AddLight();
	Fixture.GetTransform(Light).Rotation =
		Turn(180.0f, glm::vec3(0.0f, 1.0f, 0.0f)) * Turn(-25.0f, glm::vec3(1.0f, 0.0f, 0.0f));
	Fixture.Look(glm::vec3(50.0f, 100.0f, 0.0f), -90.0f);
	REQUIRE(Render.RenderAndRead());
	// A metre is 0.55 pixels: Z = -20 is at 21, and Z = 45 at 57.
	CHECK(Render.At(32, 21).G < 10);
	CHECK(Render.At(32, 57).G > 25);
	Fixture.GetLandscape().bCastShadows = false;
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.At(32, 21).G > 25);
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Ground that is changed looks changed in the next image")
{
	REQUIRE_RENDER_FIXTURE(Render);
	FLandscapeFixture Fixture(Render, FLandscape::MakeFlat({2, 2, 0.5f}));
	FLandscapeLibrary& Landscapes = Render.Renderer->GetLandscapes();
	const FLandscapeId Id = Fixture.GetLandscape().LandscapeId;
	REQUIRE(Render.RenderAndRead());
	const FPixel Before = Render.At(20, 20);

	FLandscapeBrush Tool;
	Tool.Tool = ELandscapeTool::Paint;
	Tool.Layer = 1;
	Tool.Radius = 6.0f;
	Landscapes.Replace(Id, ApplyLandscapeBrush(*Landscapes.Find(Id), Tool, glm::vec2(-8.5f, -8.5f)));
	REQUIRE(Render.RenderAndRead());
	CHECK(Render.At(20, 20).R > 3 * Render.At(20, 20).G);
	CHECK(IsNear(Render.At(50, 50), Before));

	// Another size, and then none.
	Landscapes.Replace(Id, FLandscape::MakeFlat({1, 1, 0.25f}));
	REQUIRE(Render.RenderAndRead());
	CHECK(IsNear(Render.At(32, 32), Before));
	CHECK(Render.At(5, 32).R == ClearR);
	Fixture.GetLandscape().LandscapeId = InvalidLandscapeId;
	REQUIRE(Render.RenderAndRead());
	CHECK(CountClear(Render) == Size * Size);
	CHECK(Render.Renderer->GetStats().NumMeshes == 0);
	Fixture.GetLandscape().LandscapeId = Id;
	REQUIRE(Render.RenderAndRead());
	CHECK(IsNear(Render.At(32, 32), Before));

	// Two entities with the same ground, each with its own look.
	const FEntity Second = Render.Scene.CreateEntity("Second");
	FLandscapeComponent Component = Fixture.GetLandscape();
	Component.Layers[0].Color = glm::vec3(0.9f, 0.0f, 0.0f);
	Render.Scene.GetRegistry().AddComponent<FLandscapeComponent>(Second, Component);
	Fixture.GetTransform(Second).Position.x = 16.0f;
	REQUIRE(Render.RenderAndRead());
	CHECK(IsNear(Render.At(32, 32), Before));
	CHECK(Render.At(54, 32).R > 100);
	CHECK(Render.At(54, 32).G < 20);
	CHECK(Render.Device->GetErrorCount() == 0);
}

TEST_CASE("Clicks, lines and outlines find the ground")
{
	REQUIRE_RENDER_FIXTURE(Render);
	FLandscapeFixture Fixture(Render, MakeGround({1, 1, 1.0f}, [](float X, float) { return 0.25f * X; }));
	Fixture.GetTransform(Fixture.Ground).Position = glm::vec3(0.0f, 1.0f, 0.0f);
	const FEntity Box = Render.AddBox(glm::vec3(0.0f, 8.0f, 0.0f), glm::vec3(4.0f), glm::vec4(1.0f));
	FRenderView View;
	View.CameraToWorld = Render.Scene.GetWorldMatrix(Fixture.Camera);
	CHECK(Render.Renderer->Pick(Render.Scene, View, glm::uvec2(Size), glm::vec2(10.0f, 10.0f)) == Fixture.Ground);
	CHECK(Render.Renderer->Pick(Render.Scene, View, glm::uvec2(Size), glm::vec2(32.0f, 32.0f)) == Box);

	const glm::vec3 Down(0.0f, -1.0f, 0.0f);
	const std::optional<FSurfaceHit> Hit =
		Render.Renderer->Raycast(Render.Scene, glm::vec3(8.0f, 20.0f, 3.0f), Down, 100.0f);
	REQUIRE(Hit.has_value());
	CHECK(Hit->Entity == Fixture.Ground);
	CHECK(Hit->Position.y == doctest::Approx(3.0f));
	CHECK(Hit->Normal.x < -0.2f);
	const std::optional<FSurfaceHit> OnBox =
		Render.Renderer->Raycast(Render.Scene, glm::vec3(0.0f, 20.0f, 0.0f), Down, 100.0f);
	REQUIRE(OnBox.has_value());
	CHECK(OnBox->Entity == Box);
	const FEntity Ignored[] = {Fixture.Ground};
	CHECK_FALSE(
		Render.Renderer->Raycast(Render.Scene, glm::vec3(8.0f, 20.0f, 3.0f), Down, 100.0f, Ignored).has_value());

	const std::optional<FBounds> Bounds = Render.Renderer->GetWorldBounds(Render.Scene, Ignored);
	REQUIRE(Bounds.has_value());
	CHECK(Bounds->Min == glm::vec3(-32.0f, -7.0f, -32.0f));
	CHECK(Bounds->Max == glm::vec3(32.0f, 9.0f, 32.0f));

	View.Outlined = {Fixture.Ground};
	View.CameraToWorld[3].y = 90.0f;
	REQUIRE(Render.Renderer->Render(Render.Scene, Render.Target, &View));
	REQUIRE(Render.Device->ReadbackTexture(Render.Target, Render.Pixels));
	bool bFoundOutline = false;
	for (uint32 X = 0; X < Size / 2; ++X)
	{
		bFoundOutline = bFoundOutline || Render.At(X, 32).R > 200;
	}
	CHECK(bFoundOutline);
	CHECK(Render.Device->GetErrorCount() == 0);
}
