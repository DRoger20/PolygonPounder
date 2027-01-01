#include "RenderFixture.h"

#include "Core/MeshSimplifier.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <random>
#include <vector>

// What makes scenes with many meshes over large distances fast and good to look at: leaving out what is not in the
// image, drawing copies of a mesh together, and shadow maps for near and far (TestShadowCascades.cpp has their maths).

namespace
{
FMeshRendererComponent& GetMeshRenderer(FRenderFixture& Fixture, FEntity Entity)
{
	return Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Entity);
}

void SetOcclusionEnabled(FRenderFixture& Fixture, bool bEnabled)
{
	FAmbientOcclusionSettings Settings;
	Settings.bEnabled = bEnabled;
	Fixture.Renderer->SetAmbientOcclusionSettings(Settings);
}

glm::quat Turn(float Degrees, const glm::vec3& Axis)
{
	return glm::angleAxis(glm::radians(Degrees), glm::normalize(Axis));
}

/** An image of 4 x 4 whose left half has an alpha of 0. */
FImageData MakeHalfImage()
{
	FImageData Image = FImageData::CreateSolid(4, 4, FColor8{255, 255, 255, 255});
	for (uint32 Y = 0; Y < 4; ++Y)
	{
		Image.SetPixel(0, Y, FColor8{255, 255, 255, 0});
		Image.SetPixel(1, Y, FColor8{255, 255, 255, 0});
	}
	return Image;
}

/** 4 km of white ground under light that falls towards -X at 45 degrees, so that shadows are as long as things are
 * high. */
struct FOpenLand
{
	FRenderFixture& Fixture;
	FEntity Camera;
	FEntity Light;
	FEntity Ground;

	explicit FOpenLand(FRenderFixture& InFixture) : Fixture(InFixture)
	{
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		Camera = Fixture.AddCamera(glm::vec3(0.0f));
		Light = Fixture.AddLight();
		// It shines along its own -Z.
		GetTransform(Light).Rotation =
			Turn(90.0f, glm::vec3(0.0f, 1.0f, 0.0f)) * Turn(-45.0f, glm::vec3(1.0f, 0.0f, 0.0f));
		Ground = Fixture.AddBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(4000.0f, 1.0f, 4000.0f), glm::vec4(1.0f));
	}

	FTransformComponent& GetTransform(FEntity Entity) const
	{
		return Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}

	void Look(const glm::vec3& From, float PitchDegrees) const
	{
		GetTransform(Camera).Position = From;
		GetTransform(Camera).Rotation = Turn(PitchDegrees, glm::vec3(1.0f, 0.0f, 0.0f));
	}

	/** Whether the light reaches the ground at a place that is in the image. */
	bool IsLit(float X, float Z) const
	{
		const FTransformComponent& View = GetTransform(Camera);
		const glm::vec3 Local = glm::inverse(View.Rotation) * (glm::vec3(X, 0.0f, Z) - View.Position);
		const float PixelsPerTangent = 32.0f / std::tan(glm::radians(30.0f));
		const glm::vec2 Pixel(32.0f + Local.x / -Local.z * PixelsPerTangent,
							  32.0f - Local.y / -Local.z * PixelsPerTangent);
		REQUIRE(Local.z < 0.0f);
		REQUIRE(glm::all(glm::greaterThanEqual(Pixel, glm::vec2(0.0f))));
		REQUIRE(glm::all(glm::lessThan(Pixel, glm::vec2(64.0f))));
		const FPixel Color = Fixture.At(static_cast<uint32>(Pixel.x), static_cast<uint32>(Pixel.y));
		const bool bLit = Color.R > 90;
		// Neither in between nor something else than the ground.
		CHECK((bLit || Color.R < 10));
		CHECK(PixelNear(Color, Color.R, Color.R, Color.R));
		return bLit;
	}
};
} // namespace

TEST_CASE("Meshes outside the image are left out, wherever they are")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	SetOcclusionEnabled(Fixture, false);
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(50.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, -50.0f, 0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, 50.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2000.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	const FEntity Glass = Fixture.AddBox(glm::vec3(-50.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	GetMeshRenderer(Fixture, Glass).AlphaMode = EAlphaMode::Blend;

	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
	CHECK(Fixture.Renderer->GetStats().NumMeshes == 6);
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 1);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 1);
	CHECK(Fixture.Renderer->GetStats().NumTriangles == 12);

	// The other way round, it sees only what was behind it.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Rotation =
		Turn(180.0f, glm::vec3(0.0f, 1.0f, 0.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 1);

	// A part of a mesh is enough: the camera is inside of this one's box.
	const FEntity Ground =
		Fixture.AddBox(glm::vec3(0.0f, -2.0f, 0.0f), glm::vec3(500.0f, 1.0f, 500.0f), glm::vec4(1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 2);
	CHECK(PixelNear(Fixture.At(32, 60), 255, 255, 255));
	Fixture.Scene.DestroyEntity(Ground);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("What is outside the image still casts its shadow into it")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	// Straight down onto the ground: the image is 13.8 m wide there. The light comes from +Z, 30 degrees off the
	// vertical, so that shadows fall towards -Z, up in the image.
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f, 12.0f, 0.0f));
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Rotation =
		Turn(-90.0f, glm::vec3(1.0f, 0.0f, 0.0f));
	const FEntity Light = Fixture.AddLight();
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
		Turn(-60.0f, glm::vec3(1.0f, 0.0f, 0.0f));
	Fixture.AddBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(40.0f, 1.0f, 40.0f), glm::vec4(1.0f));
	const auto IsLit = [&](float X, float Z)
	{
		constexpr float PixelsPerMetre = 4.62f;
		const auto ToPixel = [](float Metres)
		{ return static_cast<uint32>(std::lround(32.0f + Metres * PixelsPerMetre)); };
		return Fixture.At(ToPixel(X), ToPixel(Z)).R > 100;
	};
	REQUIRE(Fixture.RenderAndRead());
	CHECK(IsLit(0.0f, 4.0f));

	// A tower of 12 m at the bottom, outside the image, whose shadow is 6.9 m long.
	const FEntity Tower = Fixture.AddBox(glm::vec3(0.0f, 6.0f, 9.0f), glm::vec3(2.0f, 12.0f, 2.0f), glm::vec4(1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumMeshes == 2);
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 1);
	CHECK_FALSE(IsLit(0.0f, 4.0f));
	CHECK(IsLit(3.0f, 4.0f));
	CHECK(IsLit(0.0f, -3.0f));

	GetMeshRenderer(Fixture, Tower).bCastShadows = false;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(IsLit(0.0f, 4.0f));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Copies of a mesh are drawn together, each with a place, a colour and values of its own")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	SetOcclusionEnabled(Fixture, false);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 10.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	// 5 x 5 boxes, 2 m apart, which is 11 pixels.
	constexpr int32 Half = 2;
	const auto GetColor = [](int32 X, int32 Y)
	{ return glm::vec4(static_cast<float>(X + Half) / 4.0f, static_cast<float>(Y + Half) / 4.0f, 0.5f, 1.0f); };
	const auto GetPixelAt = [&](int32 X, int32 Y)
	{ return Fixture.At(static_cast<uint32>(32 + X * 11), static_cast<uint32>(32 - Y * 11)); };
	std::vector<FEntity> Boxes;
	for (int32 Y = -Half; Y <= Half; ++Y)
	{
		for (int32 X = -Half; X <= Half; ++X)
		{
			Boxes.push_back(Fixture.AddBox(glm::vec3(static_cast<float>(X) * 2.0f, static_cast<float>(Y) * 2.0f, 0.0f),
										   glm::vec3(1.0f),
										   GetColor(X, Y)));
		}
	}
	const auto CheckColors = [&]()
	{
		for (int32 Y = -Half; Y <= Half; ++Y)
		{
			for (int32 X = -Half; X <= Half; ++X)
			{
				CAPTURE(X);
				CAPTURE(Y);
				const glm::vec4 Color = GetColor(X, Y) * 255.0f;
				CHECK(PixelNear(GetPixelAt(X, Y), static_cast<int32>(Color.r), static_cast<int32>(Color.g), 127, 2));
			}
		}
	};
	REQUIRE(Fixture.RenderAndRead());
	CheckColors();
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 25);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 1);
	CHECK(Fixture.Renderer->GetStats().NumTriangles == 25 * 12);

	// Two that have another texture, wherever they are in the scene, are one more call.
	const FTextureId White =
		Fixture.Renderer->CreateTexture(FImageData::CreateSolid(2, 2, FColor8{255, 255, 255, 255}));
	GetMeshRenderer(Fixture, Boxes[3]).TextureId = White;
	GetMeshRenderer(Fixture, Boxes[20]).TextureId = White;
	REQUIRE(Fixture.RenderAndRead());
	CheckColors();
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 2);

	// The depth pre-pass and the shadow map draw all of them at once, since textures do not matter there.
	SetOcclusionEnabled(Fixture, true);
	Fixture.AddLight();
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 4);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Drawing copies together gives the same image and the same clicks as drawing each by itself")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.4f));
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 12.0f));
	const FEntity Light = Fixture.AddLight();
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
		Turn(-50.0f, glm::vec3(1.0f, 0.6f, 0.0f));
	const FTextureId Holes = Fixture.Renderer->CreateTexture(MakeHalfImage(), false, true);

	// Of every kind a few, all over each other: turned, mirrored, with holes, see-through, with both sides.
	std::vector<FEntity> Boxes;
	for (int32 Index = 0; Index < 72; ++Index)
	{
		const float Angle = static_cast<float>(Index) * 2.4f;
		const float Radius = 0.55f * std::sqrt(static_cast<float>(Index));
		const FEntity Box = Fixture.AddBox(
			glm::vec3(std::cos(Angle) * Radius, std::sin(Angle) * Radius, static_cast<float>(Index % 7) - 3.0f),
			glm::vec3(Index % 5 == 0 ? -1.2f : 1.2f, 1.0f, 0.8f),
			glm::vec4(static_cast<float>(Index % 3) * 0.5f, static_cast<float>(Index % 4) / 3.0f, 0.6f, 0.7f));
		Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Rotation =
			Turn(static_cast<float>(Index) * 31.0f, glm::vec3(1.0f, 2.0f, 0.5f));
		FMeshRendererComponent& Material = GetMeshRenderer(Fixture, Box);
		Material.AlphaMode = static_cast<EAlphaMode>(Index % 3);
		Material.bDoubleSided = Index % 4 == 1;
		Material.bCastShadows = Index % 11 != 0;
		Material.bReceiveShadows = Index % 13 != 0;
		Material.TextureId = Index % 2 == 0 ? Holes : InvalidTextureId;
		Material.UVScale = glm::vec2(static_cast<float>(1 + Index % 2));
		Boxes.push_back(Box);
	}

	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 12.0f));
	View.Outlined = {Boxes[4], Boxes[5], Boxes[30], Boxes[31]};
	const auto Draw = [&]()
	{
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
		REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
		return Fixture.Pixels;
	};
	const auto PickAll = [&]()
	{
		std::vector<FEntity> Found;
		for (float Y = 4.5f; Y < 64.0f; Y += 11.0f)
		{
			for (float X = 4.5f; X < 64.0f; X += 11.0f)
			{
				Found.push_back(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(X, Y)));
			}
		}
		return Found;
	};
	const std::vector<uint8> Together = Draw();
	const uint32 NumCallsTogether = Fixture.Renderer->GetStats().NumDrawCalls;
	const uint64 NumTriangles = Fixture.Renderer->GetStats().NumTriangles;
	const std::vector<FEntity> PickedTogether = PickAll();

	// Meshes of their own cannot be drawn together.
	for (const FEntity Box : Boxes)
	{
		GetMeshRenderer(Fixture, Box).MeshId =
			Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
	}
	const std::vector<uint8> Alone = Draw();
	CHECK(Alone == Together);
	CHECK(PickAll() == PickedTogether);
	CHECK(Fixture.Renderer->GetStats().NumTriangles == NumTriangles);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls > NumCallsTogether);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Thousands of meshes take a few calls, also when they come from one frame to the next")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	SetOcclusionEnabled(Fixture, false);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 70.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 0);

	// A wall of 60 x 60 boxes of 1 m without gaps: red but for one, which can be found.
	FEntity Special;
	for (int32 Index = 0; Index < 3600; ++Index)
	{
		const glm::ivec2 Cell(Index % 60, Index / 60);
		const bool bSpecial = Cell == glm::ivec2(45, 45);
		const FEntity Box =
			Fixture.AddBox(glm::vec3(glm::vec2(Cell) - 29.5f, 0.0f),
						   glm::vec3(1.0f),
						   bSpecial ? glm::vec4(0.0f, 1.0f, 0.0f, 1.0f) : glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		Special = bSpecial ? Box : Special;
	}
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 3600);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 1);
	// The special box is 15.5 m right and up of the middle, where a pixel is 1.26 m.
	const glm::vec2 Pixel(32.0f + 15.5f / 1.255f, 32.0f - 15.5f / 1.255f);
	CHECK(PixelNear(Fixture.At(10, 32), 255, 0, 0));
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 70.0f));
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), Pixel) == Special);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("In a large scene, shadows are sharp near the camera and there far away")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FOpenLand Land(Fixture);
	// A post, 2 m high and 40 cm wide, seen from 4 m above, where a pixel is 7 cm. One map for all of the ground would
	// have pixels of 2 m.
	Fixture.AddBox(glm::vec3(1.0f, 1.0f, 0.0f), glm::vec3(0.4f, 2.0f, 0.4f), glm::vec4(1.0f));
	Land.Look(glm::vec3(0.0f, 4.0f, 0.0f), -90.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK_FALSE(Land.IsLit(0.6f, 0.0f));
	CHECK_FALSE(Land.IsLit(-0.5f, 0.0f));
	CHECK_FALSE(Land.IsLit(-0.9f, 0.0f));
	CHECK(Land.IsLit(-1.5f, 0.0f));
	CHECK(Land.IsLit(-0.5f, 0.35f));
	CHECK(Land.IsLit(-0.5f, -0.35f));

	// A tower of 40 m, seen from 150 m above.
	Fixture.AddBox(glm::vec3(30.0f, 20.0f, 0.0f), glm::vec3(20.0f, 40.0f, 20.0f), glm::vec4(1.0f));
	Land.Look(glm::vec3(0.0f, 150.0f, 0.0f), -90.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK_FALSE(Land.IsLit(0.0f, 0.0f));
	CHECK_FALSE(Land.IsLit(-15.0f, 0.0f));
	CHECK(Land.IsLit(-26.0f, 0.0f));
	CHECK(Land.IsLit(0.0f, 16.0f));

	// From 300 m it has none, unless the light says so.
	Land.Look(glm::vec3(0.0f, 300.0f, 0.0f), -90.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Land.IsLit(0.0f, 0.0f));
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Land.Light).ShadowDistance = 500.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK_FALSE(Land.IsLit(0.0f, 0.0f));
	CHECK(Land.IsLit(0.0f, 30.0f));

	// None at all is a distance too.
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Land.Light).ShadowDistance = 0.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Land.IsLit(0.0f, 0.0f));
	CHECK(Fixture.Renderer->GetStats().NumShadowCascades == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A shadow that goes from one shadow map to the next has no gap")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FOpenLand Land(Fixture);
	// A beam 150 m long, 6 m above the ground and right of the camera, whose shadow is on the ground in the middle.
	Fixture.AddBox(glm::vec3(6.0f, 6.0f, -70.0f), glm::vec3(3.0f, 1.0f, 150.0f), glm::vec4(1.0f));
	for (const float Yaw : {0.0f, 4.0f, -6.0f})
	{
		CAPTURE(Yaw);
		Land.Look(glm::vec3(0.0f, 3.0f, 0.0f), -28.0f);
		FTransformComponent& Camera = Land.GetTransform(Land.Camera);
		Camera.Rotation = Turn(Yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * Camera.Rotation;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Renderer->GetStats().NumShadowCascades == MaxShadowCascades);
		for (float Z = 2.5f; Z < 45.0f; Z *= 1.04f)
		{
			CAPTURE(Z);
			CHECK_FALSE(Land.IsLit(0.0f, -Z));
			// Beside it, where that is in the image.
			if (Z > 9.0f)
			{
				CHECK(Land.IsLit(-4.0f, -Z));
			}
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Each shadow map draws only what casts shadows into it, and small scenes need just one")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	SetOcclusionEnabled(Fixture, false);
	const FOpenLand Land(Fixture);
	Land.Look(glm::vec3(0.0f, 3.0f, 0.0f), -20.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumShadowCascades == MaxShadowCascades);
	const uint64 NumOfGround = Fixture.Renderer->GetStats().NumTriangles;

	// Far behind the camera: in no map.
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f, 1.0f, 900.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumTriangles == NumOfGround);

	// 180 m in front of it: in the image and in the last map.
	Land.GetTransform(Box).Position = glm::vec3(0.0f, 1.0f, -180.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumTriangles == NumOfGround + 2 * 12);

	// Without the ground, one map holds all there is, however far away that is.
	Fixture.Scene.DestroyEntity(Land.Ground);
	for (const float Z : {-10.0f, -180.0f, -400.0f})
	{
		CAPTURE(Z);
		Land.GetTransform(Box).Position = glm::vec3(0.0f, 1.0f, Z);
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Renderer->GetStats().NumShadowCascades == 1);
		CHECK(Fixture.Renderer->GetStats().NumTriangles == 2 * 12);
	}

	// Turned away from it, there is nothing for shadows to fall on.
	Land.Look(glm::vec3(0.0f, 3.0f, -1000.0f), -20.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumShadowCascades == 0);
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 0);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Meshes far away are drawn with fewer triangles, in all passes the same ones")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetOcclusionCulling(false);
	FMeshData Ball = FMeshPrimitives::CreateSphere(1.0f, 96, 48);
	AddSimplerLevels(Ball);
	REQUIRE(Ball.Levels.size() >= 3);
	const FMeshId BallMesh = Fixture.Renderer->CreateMesh(Ball);
	REQUIRE(BallMesh != InvalidMeshId);
	// What physics makes colliders from is the mesh itself.
	CHECK(Fixture.Renderer->GetMeshGeometry(BallMesh)->Indices.size() == Ball.Indices.size());

	Fixture.AddCamera(glm::vec3(0.0f));
	Fixture.AddLight();
	const FEntity Entity = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2.5f), glm::vec3(1.0f), glm::vec4(1.0f));
	GetMeshRenderer(Fixture, Entity).MeshId = BallMesh;
	FTransformComponent& Place = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);

	// Shadow map, pre-pass and colour.
	const auto GetTrianglesPerPass = [&Fixture]
	{
		REQUIRE(Fixture.RenderAndRead());
		const FRenderStats& Stats = Fixture.Renderer->GetStats();
		REQUIRE(Stats.NumDrawCalls == 3);
		CHECK(Stats.NumTriangles % 3 == 0);
		return Stats.NumTriangles / 3;
	};
	const uint64 Near = GetTrianglesPerPass();
	const int32 NearColor = Fixture.At(32, 32).R;
	Place.Position.z = -7.0f;
	const uint64 Farther = GetTrianglesPerPass();
	Place.Position.z = -100.0f;
	const uint64 Far = GetTrianglesPerPass();
	CHECK(Near <= Ball.GetNumTriangles());
	CHECK(Farther < Near);
	CHECK(Far < Farther);
	CHECK(Far == Ball.Levels.back().Indices.size() / 3);
	// As large as it is there, it looks as it did.
	Place.Scale = glm::vec3(100.0f / 2.5f);
	CHECK(GetTrianglesPerPass() == Near);
	CHECK(PixelNear(Fixture.At(32, 32), NearColor, NearColor, NearColor));
	// The camera in the ball.
	Place.Position.z = 0.0f;
	REQUIRE(Fixture.RenderAndRead());

	// Copies with different levels are different calls, those with the same one are one.
	Place = FTransformComponent{};
	Place.Position = glm::vec3(-1.0f, 0.0f, -4.0f);
	for (uint32 Index = 0; Index < 5; ++Index)
	{
		const FEntity Copy =
			Fixture.AddBox(glm::vec3(static_cast<float>(Index), 2.0f, -60.0f), glm::vec3(1.0f), glm::vec4(1.0f));
		GetMeshRenderer(Fixture, Copy).MeshId = BallMesh;
	}
	SetOcclusionEnabled(Fixture, false);
	Fixture.Renderer->SetShadowMapSize(0);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A mesh is drawn up to its largest distance")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	Fixture.AddCamera(glm::vec3(0.0f));
	const FEntity Entity = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(2.0f), glm::vec4(1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
	GetMeshRenderer(Fixture, Entity).MaxDrawDistance = 9.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
	GetMeshRenderer(Fixture, Entity).MaxDrawDistance = 8.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));
	CHECK(Fixture.Renderer->GetStats().NumMeshes == 0);

	// What is not drawn is not clicked either.
	FRenderView View;
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(32.0f)).IsNull());
	GetMeshRenderer(Fixture, Entity).MaxDrawDistance = 0.0f;
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(32.0f)) == Entity);
}

TEST_CASE("What is behind a wall is not drawn, and the image is the same")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 0.0f));
	Fixture.AddLight();
	// A wall over the left half of the image, and rows of boxes behind it and beside it.
	Fixture.AddBox(glm::vec3(-10.0f, 0.0f, -10.0f), glm::vec3(20.0f, 20.0f, 0.5f), glm::vec4(0.2f, 0.4f, 0.8f, 1.0f));
	std::vector<FEntity> Boxes;
	for (int32 X = -4; X <= 4; ++X)
	{
		for (int32 Y = -4; Y <= 4; ++Y)
		{
			Boxes.push_back(
				Fixture.AddBox(glm::vec3(static_cast<float>(X) * 2.0f, static_cast<float>(Y) * 2.0f, -20.0f),
							   glm::vec3(1.0f),
							   glm::vec4(1.0f, 0.5f, 0.2f, 1.0f)));
		}
	}
	// Two lamps with shadows: one behind the wall, and one that shines on what can be seen.
	for (const float X : {-8.0f, 6.0f})
	{
		const FEntity Lamp = Fixture.Scene.CreateEntity("Lamp");
		FPointLightComponent& Light = Fixture.Scene.GetRegistry().AddComponent<FPointLightComponent>(Lamp);
		Light.AttenuationRadius = 5.0f;
		Light.bCastShadows = true;
		Light.Intensity = 3.0f;
		Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Lamp).Position = glm::vec3(X, 1.0f, -18.0f);
	}

	Fixture.Renderer->SetOcclusionCulling(false);
	REQUIRE(Fixture.RenderAndRead());
	const std::vector<uint8> Before = Fixture.Pixels;
	const FRenderStats All = Fixture.Renderer->GetStats();
	CHECK(All.NumHiddenMeshes == 0);
	CHECK(All.NumLocalLights == 2);
	Fixture.Renderer->SetOcclusionCulling(true);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.Pixels == Before);
	const FRenderStats Seen = Fixture.Renderer->GetStats();
	// Four columns of nine, and a part of the one in the middle can be seen.
	CHECK(Seen.NumHiddenMeshes == 36);
	CHECK(Seen.NumVisibleMeshes == All.NumVisibleMeshes - 36);
	CHECK(Seen.NumLocalLights == 1);
	CHECK(Seen.NumLightShadowFaces < All.NumLightShadowFaces);
	CHECK(Seen.NumTriangles < All.NumTriangles);

	// A wall with holes, or that one can see through, hides nothing.
	FMeshRendererComponent& Wall =
		Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Fixture.Scene.FindEntityByName("Box"));
	for (const EAlphaMode Mode : {EAlphaMode::Cutout, EAlphaMode::Blend})
	{
		Wall.AlphaMode = Mode;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Renderer->GetStats().NumHiddenMeshes == 0);
	}
	Wall.AlphaMode = EAlphaMode::Opaque;

	// The outline of something hidden shows through what is in front of it, as it did.
	FRenderView View;
	View.Outlined = {Boxes[4]};
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(Fixture.Renderer->GetStats().NumHiddenMeshes == 36);
	const std::vector<uint8> Outlined = Fixture.Pixels;
	CHECK(Outlined != Before);
	Fixture.Renderer->SetOcclusionCulling(false);
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(Outlined == Fixture.Pixels);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Leaving out what is hidden changes no pixel, whatever is in the way")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f));
	Fixture.AddLight();
	std::mt19937 Random(3);
	const auto Number = [&Random](float From, float To)
	{ return From + (To - From) * static_cast<float>(Random() % 10000u) / 9999.0f; };
	std::vector<FEntity> Boxes;
	for (uint32 Index = 0; Index < 200; ++Index)
	{
		// A few large ones among many small ones.
		const float Largest = Index < 20 ? 6.0f : 1.0f;
		Boxes.push_back(Fixture.AddBox(glm::vec3(0.0f),
									   glm::vec3(Number(0.2f, Largest), Number(0.2f, Largest), Number(0.2f, Largest)),
									   glm::vec4(Number(0.2f, 1.0f), Number(0.2f, 1.0f), Number(0.2f, 1.0f), 1.0f)));
	}
	// The samples that say what is hidden are those of the image then. With more of them, one could see something
	// through a gap that is narrower than a pixel.
	Fixture.Renderer->SetAntiAliasing(1);
	uint32 NumHidden = 0;
	for (uint32 Round = 0; Round < 8; ++Round)
	{
		for (const FEntity Box : Boxes)
		{
			FTransformComponent& Place = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box);
			Place.Position = glm::vec3(Number(-10.0f, 10.0f), Number(-10.0f, 10.0f), Number(-25.0f, -4.0f));
			Place.Rotation = Turn(Number(0.0f, 360.0f), glm::vec3(Number(0.1f, 1.0f), Number(-1.0f, 1.0f), 0.3f));
		}
		Fixture.Renderer->SetOcclusionCulling(false);
		REQUIRE(Fixture.RenderAndRead());
		const std::vector<uint8> Before = Fixture.Pixels;
		Fixture.Renderer->SetOcclusionCulling(true);
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Pixels == Before);
		NumHidden += Fixture.Renderer->GetStats().NumHiddenMeshes;
	}
	CHECK(NumHidden > 100);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
