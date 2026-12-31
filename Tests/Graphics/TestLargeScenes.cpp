#include "RenderFixture.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <vector>

// What makes scenes with many meshes over large distances fast and good to look at: leaving out what is not in the
// image, drawing copies of a mesh together.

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
