#include "RenderFixture.h"

#include <glm/gtc/quaternion.hpp>

#include <cstdlib>
#include <vector>

// Smooth edges: the scene is drawn with several samples per pixel (FRenderer::SetAntiAliasing).

namespace
{
/** How many pixels have a red that is neither black nor white, which only edges have here. */
int32 CountGrey(const FRenderFixture& Fixture)
{
	int32 Count = 0;
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			const int32 Red = Fixture.At(X, Y).R;
			Count += Red > 20 && Red < 235 ? 1 : 0;
		}
	}
	return Count;
}

/** The sum of all pixels' reds, in white pixels: the area of what is white. */
float GetArea(const FRenderFixture& Fixture)
{
	float Sum = 0.0f;
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			Sum += static_cast<float>(Fixture.At(X, Y).R) / 255.0f;
		}
	}
	return Sum;
}

void SetOcclusion(FRenderFixture& Fixture, bool bEnabled, float Intensity = 1.0f)
{
	FAmbientOcclusionSettings Settings;
	Settings.bEnabled = bEnabled;
	Settings.Intensity = Intensity;
	Fixture.Renderer->SetAmbientOcclusionSettings(Settings);
}

/** A white square on black, turned by 20 degrees, in the middle of the image. */
FEntity AddTurnedSquare(FRenderFixture& Fixture)
{
	SetOcclusion(Fixture, false);
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 3.0f));
	Fixture.Scene.GetRegistry().GetComponent<FCameraComponent>(Camera).ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	const FEntity Square = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f, 2.0f, 0.01f), glm::vec4(1.0f));
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Square).Rotation =
		glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	return Square;
}
} // namespace

TEST_CASE("The number of samples is the most the device supports up to what is asked for")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	CHECK(Fixture.Renderer->GetAntiAliasing() == 4);
	CHECK(Fixture.Device->GetSupportedSampleCount(0) == 1);
	CHECK(Fixture.Device->GetSupportedSampleCount(1) == 1);
	CHECK(Fixture.Device->GetSupportedSampleCount(3) <= 2);
	CHECK(Fixture.Device->GetSupportedSampleCount(4) == 4);
	CHECK(Fixture.Device->GetSupportedSampleCount(7) == 4);
	const uint32 Most = Fixture.Device->GetSupportedSampleCount(1000);
	CHECK((Most == 4 || Most == 8));
	Fixture.Renderer->SetAntiAliasing(1000);
	CHECK(Fixture.Renderer->GetAntiAliasing() == Most);
	Fixture.Renderer->SetAntiAliasing(0);
	CHECK(Fixture.Renderer->GetAntiAliasing() == 1);
}

TEST_CASE("Edges of meshes are smooth with anti-aliasing and jagged without, and their place is the same")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	AddTurnedSquare(Fixture);
	// Its sides are 36.9 pixels long where the image is 3.46 m wide; its front is 5 mm nearer.
	constexpr float Area = 37.05f * 37.05f;
	std::vector<uint8> First;
	for (const uint32 NumSamples : {4u, 1u, 2u, 8u, 4u})
	{
		Fixture.Renderer->SetAntiAliasing(NumSamples);
		CAPTURE(Fixture.Renderer->GetAntiAliasing());
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
		CHECK(PixelNear(Fixture.At(4, 4), 0, 0, 0));
		CHECK(GetArea(Fixture) == doctest::Approx(Area).epsilon(0.01));
		if (Fixture.Renderer->GetAntiAliasing() == 1)
		{
			CHECK(CountGrey(Fixture) == 0);
		}
		else
		{
			// The four edges cross more than 120 pixels, about half of them between two samples.
			CHECK(CountGrey(Fixture) > 55);
		}
		if (NumSamples == 4)
		{
			// Going there and back changes nothing.
			First = First.empty() ? Fixture.Pixels : First;
			CHECK(Fixture.Pixels == First);
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Edges are as smooth where something is a lot brighter than white")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FEntity Square = AddTurnedSquare(Fixture);
	REQUIRE(Fixture.RenderAndRead());
	const std::vector<uint8> White = Fixture.Pixels;
	FMeshRendererComponent& Material = Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Square);
	Material.EmissiveColor = glm::vec3(1.0f);
	Material.EmissiveIntensity = 500.0f;
	REQUIRE(Fixture.RenderAndRead());
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			CAPTURE(X);
			CAPTURE(Y);
			const FPixel Expected = GetPixel(White, Size, X, Y);
			CHECK(PixelNear(Fixture.At(X, Y), Expected.R, Expected.G, Expected.B));
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The edges of holes in cutout surfaces are smooth too")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FEntity Square = AddTurnedSquare(Fixture);
	// The left half of its texture is a hole, whose edge goes through the middle of the square.
	FImageData Image = FImageData::CreateSolid(64, 64, FColor8{255, 255, 255, 255});
	for (uint32 Y = 0; Y < 64; ++Y)
	{
		for (uint32 X = 0; X < 32; ++X)
		{
			Image.SetPixel(X, Y, FColor8{255, 255, 255, 0});
		}
	}
	FMeshRendererComponent& Material = Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Square);
	Material.AlphaMode = EAlphaMode::Cutout;
	REQUIRE(Fixture.RenderAndRead());
	const int32 NumGreyOfSquare = CountGrey(Fixture);
	Material.TextureId = Fixture.Renderer->CreateTexture(Image, false);

	// With and without the depth pre-pass, which has to leave out the same samples.
	for (const bool bOcclusion : {true, false})
	{
		CAPTURE(bOcclusion);
		SetOcclusion(Fixture, bOcclusion, 0.0f);
		Fixture.Renderer->SetAntiAliasing(4);
		REQUIRE(Fixture.RenderAndRead());
		CHECK(GetArea(Fixture) == doctest::Approx(37.05f * 37.05f / 2.0f).epsilon(0.03));
		// Three quarters of the square's own edges are gone or halved, and there is a new one of 37 pixels.
		CHECK(CountGrey(Fixture) > NumGreyOfSquare / 2 + 20);
		Fixture.Renderer->SetAntiAliasing(1);
		REQUIRE(Fixture.RenderAndRead());
		CHECK(CountGrey(Fixture) == 0);
		CHECK(GetArea(Fixture) == doctest::Approx(37.05f * 37.05f / 2.0f).epsilon(0.03));
	}

	// Alpha that is the same all over is all there or not at all, at the cutoff itself too.
	Material.TextureId = InvalidTextureId;
	Material.AlphaCutoff = 0.5f;
	Fixture.Renderer->SetAntiAliasing(4);
	Material.BaseColor.a = 0.5f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255));
	Material.BaseColor.a = 0.49f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Everything but the edges looks the same with and without anti-aliasing")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// What reads the scene's depth, or is drawn with it: occlusion in the corner, shadows, sky, glass, a widget in the
	// world behind a box, and an outline.
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.5f));
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 6.0f));
	const FEntity Light = Fixture.AddLight();
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
		glm::angleAxis(glm::radians(-40.0f), glm::normalize(glm::vec3(1.0f, 0.3f, 0.0f)));
	Fixture.AddBox(glm::vec3(0.0f, -1.5f, 0.0f), glm::vec3(5.0f, 0.5f, 5.0f), glm::vec4(0.8f, 0.7f, 0.6f, 1.0f));
	Fixture.AddBox(glm::vec3(0.0f, -0.5f, -2.0f), glm::vec3(5.0f, 2.0f, 0.5f), glm::vec4(0.3f, 0.7f, 0.9f, 1.0f));
	const FEntity Box = Fixture.AddBox(glm::vec3(-0.8f, -0.75f, 0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	const FEntity Glass =
		Fixture.AddBox(glm::vec3(1.0f, -0.5f, 0.5f), glm::vec3(1.0f), glm::vec4(0.2f, 0.9f, 0.3f, 0.4f));
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.GetComponent<FMeshRendererComponent>(Glass).AlphaMode = EAlphaMode::Blend;
	const FEntity Sky = Fixture.Scene.CreateEntity("Sky");
	Registry.AddComponent<FEnvironmentComponent>(Sky).EnvironmentId =
		Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(16, 8, glm::vec3(0.2f, 0.3f, 0.6f)));
	const FEntity Label = Fixture.Scene.CreateEntity("Label");
	Registry.GetComponent<FTransformComponent>(Label).Position = glm::vec3(-0.8f, -0.2f, -1.0f);
	FWidgetComponent& Widget = Registry.AddComponent<FWidgetComponent>(Label);
	Widget.Space = EWidgetSpace::World;
	Widget.Size = glm::vec2(400.0f);
	Registry.AddComponent<FImageComponent>(Label).Color = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);

	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 6.0f));
	View.Outlined = {Box};
	for (const bool bOcclusion : {true, false})
	{
		CAPTURE(bOcclusion);
		SetOcclusion(Fixture, bOcclusion);
		std::vector<uint8> Images[2];
		for (const uint32 Index : {0u, 1u})
		{
			Fixture.Renderer->SetAntiAliasing(Index == 0 ? 1 : 4);
			REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
			REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Images[Index]));
		}
		int32 NumDifferent = 0;
		int32 NumRed = 0;
		for (size_t Pixel = 0; Pixel < Images[0].size(); Pixel += 4)
		{
			int32 Difference = 0;
			for (size_t Channel = 0; Channel < 3; ++Channel)
			{
				Difference = std::max(Difference, std::abs(Images[0][Pixel + Channel] - Images[1][Pixel + Channel]));
			}
			NumDifferent += Difference > 6 ? 1 : 0;
			NumRed += Images[1][Pixel] > 200 && Images[1][Pixel + 1] < 60 ? 1 : 0;
		}
		// Of 4096 pixels; the edges of all this are about 500 long.
		CHECK(NumDifferent < 500);
		CHECK(NumDifferent > 50);
		// The widget is there, but not in front of the box.
		CHECK(NumRed > 20);
		CHECK_FALSE((GetPixel(Images[1], Size, 24, 40).R > 200 && GetPixel(Images[1], Size, 24, 40).G < 60));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
