#include "GraphicsTestUtils.h"

#include "Core/Scene.h"
#include "Graphics/Renderer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cmath>
#include <limits>

namespace
{
constexpr uint32 Size = 64;

// Clear colour of a default camera (0.05, 0.06, 0.08) in 8 bit.
constexpr int32 ClearR = 13;
constexpr int32 ClearG = 15;
constexpr int32 ClearB = 20;

struct FRenderFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	FScene Scene;
	nvrhi::TextureHandle Target;
	FMeshId BoxMesh = InvalidMeshId;
	std::vector<uint8> Pixels;

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		Renderer = FRenderer::Create(*Device);
		if (Renderer)
		{
			// Existing tests assert exact linear values; tone mapping is covered by its own tests.
			Renderer->SetTonemapSettings(FTonemapSettings{ETonemapper::Linear, 1.0f});
		}
		Target = Device->CreateRenderTarget(Size, Size, nvrhi::Format::RGBA8_UNORM, "RendererTest");
		BoxMesh = Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
		return Renderer && Target && BoxMesh != InvalidMeshId;
	}

	FEntity AddCamera(const glm::vec3& Position)
	{
		const FEntity Camera = Scene.CreateEntity("Camera");
		Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position = Position;
		return Camera;
	}

	/** Light travelling along -Z (lighting +Z faces) unless flipped to travel along +Z. */
	FEntity AddLight(bool bFlipped = false)
	{
		const FEntity Light = Scene.CreateEntity("Light");
		Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Light);
		if (bFlipped)
		{
			Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
				glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		}
		return Light;
	}

	FEntity AddBox(const glm::vec3& Position, const glm::vec3& Scale, const glm::vec4& Color)
	{
		const FEntity Box = Scene.CreateEntity("Box");
		FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Box);
		Transform.Position = Position;
		Transform.Scale = Scale;
		Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Box, FMeshRendererComponent{BoxMesh, Color});
		return Box;
	}

	bool RenderAndRead() { return Renderer->Render(Scene, Target) && Device->ReadbackTexture(Target, Pixels); }

	FPixel At(uint32 X, uint32 Y) const { return GetPixel(Pixels, Size, X, Y); }
};
} // namespace

#define REQUIRE_RENDER_FIXTURE(Name)                                                                                   \
	FRenderFixture Name;                                                                                               \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

TEST_CASE("Renderer draws a lit box in the centre of the frame")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));

	REQUIRE(Fixture.RenderAndRead());

	// Front face is lit head-on: base * (ambient 0.08 + 1.0 light).
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(PixelNear(Fixture.At(2, 2), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(61, 61), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Mirrored entities show their outside: a negative scale flips which faces are culled")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	// One negative scale mirrors the box; without flipping the culled side the front face would be dropped and the
	// unlit inside of the back face would show.
	const FEntity Box =
		Fixture.AddBox(glm::vec3(0.0f), glm::vec3(-1.0f, 1.0f, 1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));

	// Two negative scales cancel out, and the box draws as it always did.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Scale = glm::vec3(-1.0f, -1.0f, 1.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Faces turned away from the light only receive ambient light")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight(true);
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));

	REQUIRE(Fixture.RenderAndRead());

	// Also proves back-face culling is correct: if the inside of the box were drawn, its far face (normal -Z)
	// would be fully lit by this light and the pixel would be bright.
	CHECK(PixelNear(Fixture.At(32, 32), 10, 5, 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Nearer geometry occludes farther geometry regardless of draw order")
{
	for (const bool bNearFirst : {true, false})
	{
		REQUIRE_RENDER_FIXTURE(Fixture);
		Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 8.0f));
		Fixture.AddLight();
		const glm::vec4 Red(1.0f, 0.0f, 0.0f, 1.0f);
		const glm::vec4 Green(0.0f, 1.0f, 0.0f, 1.0f);
		if (bNearFirst)
		{
			Fixture.AddBox(glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(1.0f), Red);
			Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2.0f), glm::vec3(4.0f), Green);
		}
		else
		{
			Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2.0f), glm::vec3(4.0f), Green);
			Fixture.AddBox(glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(1.0f), Red);
		}

		REQUIRE(Fixture.RenderAndRead());

		const FPixel Centre = Fixture.At(32, 32);
		CHECK(Centre.R > 200);
		CHECK(Centre.G < 40);
		// Away from the small box the big green one shows through.
		const FPixel Edge = Fixture.At(32, 22);
		CHECK(Edge.G > 100);
		CHECK(Edge.R < 40);
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
}

TEST_CASE("World up renders toward the top of the image and world right toward the right")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	Fixture.AddBox(glm::vec3(1.5f, 1.5f, 0.0f), glm::vec3(1.0f), glm::vec4(1.0f));

	REQUIRE(Fixture.RenderAndRead());

	// Upper right quadrant has the box; the other quadrants are clear.
	CHECK(Fixture.At(50, 13).R > 150);
	CHECK(PixelNear(Fixture.At(13, 13), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(50, 50), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(13, 50), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Child entities render at their parent relative position")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position = glm::vec3(1.5f, 0.0f, 0.0f);
	const FEntity Child = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.Scene.SetParent(Child, Parent);

	REQUIRE(Fixture.RenderAndRead());

	CHECK(Fixture.At(50, 32).R > 150);
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));
}

TEST_CASE("A scene without a camera clears the target and reports failure")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));

	CHECK_FALSE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Renderer rejects invalid meshes and targets")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	CHECK(Fixture.Renderer->GetNumMeshes() == 1);
	CHECK(Fixture.Renderer->IsValidMesh(Fixture.BoxMesh));
	CHECK_FALSE(Fixture.Renderer->IsValidMesh(InvalidMeshId));
	CHECK_FALSE(Fixture.Renderer->IsValidMesh(1));

	// The shape stays readable, for collision.
	const FMeshData Box = FMeshPrimitives::CreateBox(glm::vec3(1.0f));
	const FMeshGeometry* Geometry = Fixture.Renderer->GetMeshGeometry(Fixture.BoxMesh);
	REQUIRE(Geometry != nullptr);
	CHECK(Geometry->Indices == Box.Indices);
	REQUIRE(Geometry->Positions.size() == Box.Vertices.size());
	CHECK(Geometry->Positions[5] == Box.Vertices[5].Position);
	CHECK(Fixture.Renderer->GetMeshGeometry(InvalidMeshId) == nullptr);
	CHECK(Fixture.Renderer->GetMeshGeometry(1) == nullptr);

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Fixture.Renderer->CreateMesh(FMeshData{}) == InvalidMeshId);
	CHECK_FALSE(Fixture.Renderer->Render(Fixture.Scene, nullptr));

	nvrhi::TextureDesc NotRenderable;
	NotRenderable.width = 4;
	NotRenderable.height = 4;
	NotRenderable.format = nvrhi::Format::RGBA8_UNORM;
	NotRenderable.debugName = "NotRenderable";
	nvrhi::TextureHandle Texture = Fixture.Device->GetDevice()->createTexture(NotRenderable);
	CHECK_FALSE(Fixture.Renderer->Render(Fixture.Scene, Texture));
	FLog::SetSink(nullptr);

	CHECK(Fixture.Renderer->GetNumMeshes() == 1);
}

TEST_CASE("Meshes with invalid mesh ids in the scene are skipped")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	const FEntity Broken = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Broken).MeshId = 99;

	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Spheres shade smoothly with a bright side toward the light")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FMeshId Sphere = Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateSphere(1.5f, 32, 16));
	REQUIRE(Sphere != InvalidMeshId);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));

	// Light travelling toward -X and -Z: the sphere's +X/+Z side is lit.
	const FEntity Light = Fixture.Scene.CreateEntity("Light");
	Fixture.Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Light);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
		glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));

	const FEntity Ball = Fixture.Scene.CreateEntity("Ball");
	Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Ball,
																	 FMeshRendererComponent{Sphere, glm::vec4(1.0f)});

	REQUIRE(Fixture.RenderAndRead());

	const FPixel Lit = Fixture.At(38, 32);
	const FPixel Dark = Fixture.At(26, 32);
	CHECK(Lit.R > Dark.R + 40);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
const FColor8 TexRed{255, 0, 0, 255};
const FColor8 TexBlue{0, 0, 255, 255};

/** Adds a 2 unit box at the origin carrying the given texture, viewed head-on from +Z. */
FEntity AddTexturedBox(FRenderFixture& Fixture, FTextureId Texture, const glm::vec2& UVScale = glm::vec2(1.0f))
{
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f), glm::vec4(1.0f));
	FMeshRendererComponent& Renderer = Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box);
	Renderer.TextureId = Texture;
	Renderer.UVScale = UVScale;
	return Box;
}
} // namespace

TEST_CASE("Textures appear upright and unmirrored on the front face")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// 2x2 checker: top-left red, top-right blue, bottom-left blue, bottom-right red.
	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateCheckerboard(2, 2, 1, TexRed, TexBlue), false);
	REQUIRE(Fixture.Renderer->IsValidTexture(Texture));
	AddTexturedBox(Fixture, Texture);

	REQUIRE(Fixture.RenderAndRead());

	const FPixel TopLeft = Fixture.At(25, 25);
	const FPixel TopRight = Fixture.At(39, 25);
	const FPixel BottomLeft = Fixture.At(25, 39);
	const FPixel BottomRight = Fixture.At(39, 39);
	CHECK((TopLeft.R > 180 && TopLeft.B < 70));
	CHECK((TopRight.B > 180 && TopRight.R < 70));
	CHECK((BottomLeft.B > 180 && BottomLeft.R < 70));
	CHECK((BottomRight.R > 180 && BottomRight.B < 70));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("UV scale tiles the texture with the repeat sampler")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateCheckerboard(2, 2, 1, TexRed, TexBlue), false);
	AddTexturedBox(Fixture, Texture, glm::vec2(2.0f));

	REQUIRE(Fixture.RenderAndRead());

	// The box now shows a 4x4 grid of cells, each about 7 pixels wide, red in the top-left cell.
	CHECK((Fixture.At(21, 21).R > 200 && Fixture.At(21, 21).B < 60));
	CHECK((Fixture.At(28, 21).B > 200 && Fixture.At(28, 21).R < 60));
	CHECK((Fixture.At(35, 21).R > 200 && Fixture.At(35, 21).B < 60));
	CHECK((Fixture.At(21, 28).B > 200 && Fixture.At(21, 28).R < 60));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Base colour tints the texture")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateSolid(1, 1, FColor8{255, 255, 255, 255}), false);
	const FEntity Box = AddTexturedBox(Fixture, Texture);
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box).BaseColor =
		glm::vec4(0.5f, 0.25f, 0.1f, 1.0f);

	REQUIRE(Fixture.RenderAndRead());

	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Textures with mip chains render without errors and minify to the average colour")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// A 256x256 one pixel checkerboard squeezed into roughly 30 screen pixels must resolve to mid purple.
	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateCheckerboard(256, 256, 1, TexRed, TexBlue), true);
	REQUIRE(Fixture.Renderer->IsValidTexture(Texture));
	AddTexturedBox(Fixture, Texture);

	REQUIRE(Fixture.RenderAndRead());

	for (const uint32 X : {26u, 32u, 38u})
	{
		const FPixel Pixel = Fixture.At(X, 32);
		CHECK(Pixel.R > 90);
		CHECK(Pixel.R < 170);
		CHECK(Pixel.B > 90);
		CHECK(Pixel.B < 170);
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Non power of two textures upload and render")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateSolid(37, 19, FColor8{0, 255, 0, 255}), true);
	REQUIRE(Fixture.Renderer->IsValidTexture(Texture));
	AddTexturedBox(Fixture, Texture);

	REQUIRE(Fixture.RenderAndRead());

	CHECK((Fixture.At(32, 32).G > 200 && Fixture.At(32, 32).R < 40));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Invalid textures and texture ids are handled")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	CHECK(Fixture.Renderer->GetNumTextures() == 0);
	CHECK_FALSE(Fixture.Renderer->IsValidTexture(0));
	CHECK_FALSE(Fixture.Renderer->IsValidTexture(InvalidTextureId));

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Fixture.Renderer->CreateTexture(FImageData{}) == InvalidTextureId);
	FLog::SetSink(nullptr);
	CHECK(Fixture.Renderer->GetNumTextures() == 0);

	// A mesh pointing at a texture id that does not exist falls back to the white texture.
	const FEntity Box = AddTexturedBox(Fixture, 77);
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box).BaseColor =
		glm::vec4(0.5f, 0.25f, 0.1f, 1.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
FEntity AddMaterialBox(FRenderFixture& Fixture, const glm::vec4& Color, float Metallic, float Roughness)
{
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f), Color);
	FMeshRendererComponent& Renderer = Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box);
	Renderer.Metallic = Metallic;
	Renderer.Roughness = Roughness;
	return Box;
}

FEntity AddMaterialSphere(FRenderFixture& Fixture, float Metallic, float Roughness)
{
	const FEntity Sphere = Fixture.Scene.CreateEntity("Sphere");
	Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(
		Sphere,
		FMeshRendererComponent{Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateSphere(1.5f, 48, 24)),
							   glm::vec4(1.0f),
							   InvalidTextureId,
							   glm::vec2(1.0f),
							   Metallic,
							   Roughness});
	return Sphere;
}
} // namespace

TEST_CASE("Metals receive no diffuse ambient light while dielectrics do")
{
	for (const float Metallic : {0.0f, 1.0f})
	{
		REQUIRE_RENDER_FIXTURE(Fixture);
		Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
		Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
		AddMaterialBox(Fixture, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f), Metallic, 0.5f);

		REQUIRE(Fixture.RenderAndRead());

		if (Metallic == 0.0f)
		{
			CHECK(PixelNear(Fixture.At(32, 32), 128, 128, 128));
		}
		else
		{
			CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0));
		}
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
}

TEST_CASE("Metal specular is tinted by the base colour")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	AddMaterialBox(Fixture, glm::vec4(1.0f, 0.4f, 0.1f, 1.0f), 1.0f, 0.6f);

	REQUIRE(Fixture.RenderAndRead());

	const FPixel Pixel = Fixture.At(32, 32);
	CHECK(Pixel.R > Pixel.G);
	CHECK(Pixel.G > Pixel.B);
	CHECK(Pixel.R > 100);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Lower roughness gives a tighter and brighter specular highlight")
{
	SKIP_WITHOUT_TEST_DEVICE();
	auto Measure = [](float Roughness, uint32& OutCentre, uint32& OutOffCentre)
	{
		REQUIRE_RENDER_FIXTURE(Fixture);
		Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 6.0f));
		Fixture.AddLight();
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		AddMaterialSphere(Fixture, 1.0f, Roughness);
		REQUIRE(Fixture.RenderAndRead());
		OutCentre = Fixture.At(32, 32).R;
		OutOffCentre = Fixture.At(32, 32 + 14).R;
		CHECK(Fixture.Device->GetErrorCount() == 0);
	};

	uint32 SmoothCentre = 0, SmoothOff = 0, RoughCentre = 0, RoughOff = 0;
	Measure(0.25f, SmoothCentre, SmoothOff);
	Measure(0.9f, RoughCentre, RoughOff);

	CHECK(SmoothCentre > RoughCentre);
	// The smooth sphere falls off much faster away from the highlight.
	CHECK(SmoothOff * RoughCentre < RoughOff * SmoothCentre);
}

namespace
{
/** A 1x1 texture of one colour, stored as sRGB or linear. */
FTextureId CreateSolidTexture(FRenderFixture& Fixture, const FColor8& Color, bool bSRGB = false)
{
	const FTextureId Texture = Fixture.Renderer->CreateTexture(FImageData::CreateSolid(1, 1, Color), false, bSRGB);
	REQUIRE(Fixture.Renderer->IsValidTexture(Texture));
	return Texture;
}

FMeshRendererComponent& GetMeshRenderer(FRenderFixture& Fixture, FEntity Entity)
{
	return Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Entity);
}
} // namespace

TEST_CASE("Normal maps bend the shading normal: red along U, green up the texture, mirrored or not")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Box = AddMaterialBox(Fixture, glm::vec4(1.0f), 0.0f, 1.0f);
	const FEntity Light = Fixture.AddLight();
	// Taken once every entity exists, so that no component storage moves afterwards.
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);
	glm::quat& LightRotation = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation;

	// Tangent space normals tilted 45 degrees (x along U, y up the texture, z out of the surface).
	const FTextureId TowardU = CreateSolidTexture(Fixture, FColor8{218, 128, 218, 255});
	const FTextureId AgainstU = CreateSolidTexture(Fixture, FColor8{37, 128, 218, 255});
	const FTextureId Up = CreateSolidTexture(Fixture, FColor8{128, 218, 218, 255});
	const FTextureId Down = CreateSolidTexture(Fixture, FColor8{128, 37, 218, 255});
	const auto Measure = [&](FTextureId NormalMap)
	{
		Renderer.NormalTextureId = NormalMap;
		REQUIRE(Fixture.RenderAndRead());
		return static_cast<int32>(Fixture.At(32, 32).R);
	};

	// Light from the right (+X): bending toward +X (U grows to the right on the front face) faces it.
	LightRotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	const int32 Flat = Measure(InvalidTextureId);
	CHECK(Measure(TowardU) > Flat + 30);
	CHECK(Measure(AgainstU) < Flat - 100);
	Renderer.NormalScale = 0.0f;
	CHECK(Measure(AgainstU) == Flat);
	Renderer.NormalScale = 1.0f;

	// Light from above: green bends the normal up the texture, which is up on screen.
	LightRotation = glm::angleAxis(glm::radians(-45.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK(Measure(InvalidTextureId) == Flat);
	CHECK(Measure(Up) > Flat + 30);
	CHECK(Measure(Down) < Flat - 100);

	// A mirrored box shows its texture mirrored left to right, bumps included, but still the right way up.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Scale = glm::vec3(-2.0f, 2.0f, 2.0f);
	CHECK(Measure(Up) > Flat + 30);
	CHECK(Measure(Down) < Flat - 100);
	LightRotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(Measure(TowardU) < Flat - 100);
	CHECK(Measure(AgainstU) > Flat + 30);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Emitted light adds to the surface's colour, scaled by its texture and intensity")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);

	// Black by default, so nothing glows.
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0, 1));

	Renderer.EmissiveColor = glm::vec3(0.5f, 0.25f, 0.0f);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 128, 64, 0, 1));
	Renderer.EmissiveColor = glm::vec3(0.25f, 0.125f, 0.0f);
	Renderer.EmissiveIntensity = 2.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 128, 64, 0, 1));
	Renderer.EmissiveIntensity = -1.0f;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0, 1));

	// The texture is a colour, upright like the base colour's (top left red).
	Renderer.EmissiveColor = glm::vec3(1.0f);
	Renderer.EmissiveIntensity = 0.5f;
	Renderer.EmissiveTextureId =
		Fixture.Renderer->CreateTexture(FImageData::CreateCheckerboard(2, 2, 1, TexRed, TexBlue), false, true);
	REQUIRE(Fixture.RenderAndRead());
	// Filtering blends a little of the neighbouring cell in.
	CHECK(PixelNear(Fixture.At(25, 25), 128, 0, 0, 12));
	CHECK(PixelNear(Fixture.At(39, 25), 0, 0, 128, 12));

	// Emitted light is not lit: it shows the same with a light on the other side.
	Fixture.AddLight(true);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(25, 25), 128, 0, 0, 12));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Metallic and occlusion maps multiply their values, read as data even from sRGB textures")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	const FEntity Box = AddMaterialBox(Fixture, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f), 1.0f, 0.5f);
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);
	const FTextureId Black = CreateSolidTexture(Fixture, FColor8{0, 0, 0, 255});
	const FTextureId White = CreateSolidTexture(Fixture, FColor8{255, 255, 255, 255});
	// 128 is 0.502 as data; read as an sRGB colour it would be 0.216.
	const FTextureId Grey = CreateSolidTexture(Fixture, FColor8{128, 128, 128, 255}, true);

	// Ambient light reaches only the diffuse part, which metals lack (see the metal test above).
	Renderer.MetallicTextureId = Black;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 128, 128, 128));
	Renderer.MetallicTextureId = White;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0));
	Renderer.MetallicTextureId = Grey;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 64, 64, 64, 2));

	Renderer.Metallic = 0.0f;
	Renderer.MetallicTextureId = InvalidTextureId;
	Renderer.OcclusionTextureId = Black;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0));
	Renderer.OcclusionTextureId = White;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 128, 128, 128));
	// 0.502 occluded, brightened by the multi-bounce approximation for a 0.5 albedo to 0.683: 0.5 * 0.683 = 0.341.
	Renderer.OcclusionTextureId = Grey;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 87, 87, 87, 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Material maps are read from the channel each one is set to")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	const FEntity Box = AddMaterialBox(Fixture, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f), 1.0f, 0.5f);
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);
	const FTextureId Packed = CreateSolidTexture(Fixture, FColor8{255, 128, 0, 64}, true);
	const auto Measure = [&]
	{
		REQUIRE(Fixture.RenderAndRead());
		return Fixture.At(32, 32);
	};

	// Ambient light reaches only the part that is not metal: 0.5 * (1 - the channel).
	Renderer.MetallicTextureId = Packed;
	CHECK(PixelNear(Measure(), 0, 0, 0));
	Renderer.MetallicChannel = ETextureChannel::Green;
	CHECK(PixelNear(Measure(), 64, 64, 64, 2));
	Renderer.MetallicChannel = ETextureChannel::Blue;
	CHECK(PixelNear(Measure(), 128, 128, 128));
	Renderer.MetallicChannel = ETextureChannel::Alpha;
	CHECK(PixelNear(Measure(), 96, 96, 96, 2));

	// One texture for all three maps, as glTF has them: unoccluded (red) and not metal (blue). The grey levels of
	// occlusion are the ones the test above explains.
	Renderer.MetallicChannel = ETextureChannel::Blue;
	Renderer.RoughnessTextureId = Packed;
	Renderer.RoughnessChannel = ETextureChannel::Green;
	Renderer.OcclusionTextureId = Packed;
	CHECK(PixelNear(Measure(), 128, 128, 128));
	Renderer.OcclusionChannel = ETextureChannel::Green;
	CHECK(PixelNear(Measure(), 87, 87, 87, 2));
	Renderer.OcclusionChannel = ETextureChannel::Blue;
	CHECK(PixelNear(Measure(), 0, 0, 0));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A roughness map multiplies the roughness, so a grey map matches the same roughness without one")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 6.0f));
	const FEntity Light = Fixture.AddLight();
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Sphere = AddMaterialSphere(Fixture, 1.0f, 128.0f / 255.0f);
	// Dim enough that the highlight does not saturate.
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Light).Intensity = 0.25f;
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Sphere);
	// The highlight's profile, from its centre outwards.
	const auto Measure = [&]
	{
		REQUIRE(Fixture.RenderAndRead());
		std::array<int32, 4> Profile{};
		for (uint32 Step = 0; Step < Profile.size(); ++Step)
		{
			Profile[Step] = Fixture.At(32, 32 + Step * 4).R;
		}
		return Profile;
	};
	const auto Near = [](const std::array<int32, 4>& A, const std::array<int32, 4>& B, int32 Tolerance)
	{
		for (size_t Step = 0; Step < A.size(); ++Step)
		{
			if (std::abs(A[Step] - B[Step]) > Tolerance)
			{
				return false;
			}
		}
		return true;
	};
	const std::array<int32, 4> Scalar = Measure();
	Renderer.Roughness = 0.216f;
	const std::array<int32, 4> AsColour = Measure();
	CHECK_FALSE(Near(Scalar, AsColour, 10));

	// An sRGB texture of 128 is read as 0.502, not as the colour 0.216.
	Renderer.Roughness = 1.0f;
	Renderer.RoughnessTextureId = CreateSolidTexture(Fixture, FColor8{128, 128, 128, 255}, true);
	CHECK(Near(Measure(), Scalar, 1));

	// The same roughness in the green channel of a packed map, whose red one is fully rough.
	Renderer.RoughnessTextureId = CreateSolidTexture(Fixture, FColor8{255, 128, 0, 255});
	CHECK_FALSE(Near(Measure(), Scalar, 10));
	Renderer.RoughnessChannel = ETextureChannel::Green;
	CHECK(Near(Measure(), Scalar, 1));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** Renders a head-on lit grey box and returns the centre pixel. Light intensity may exceed 1 (HDR). */
FPixel RenderGreyBox(float Grey, float LightIntensity, const FTonemapSettings& Settings, bool& bOutOk)
{
	FRenderFixture Fixture;
	bOutOk = Fixture.Init();
	if (!bOutOk)
	{
		return FPixel{};
	}
	Fixture.Renderer->SetTonemapSettings(Settings);
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	const FEntity Light = Fixture.AddLight();
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Light).Intensity = LightIntensity;
	// Fully rough dielectric keeps the specular contribution negligible.
	AddMaterialBox(Fixture, glm::vec4(Grey, Grey, Grey, 1.0f), 0.0f, 1.0f);
	bOutOk = Fixture.RenderAndRead() && Fixture.Device->GetErrorCount() == 0;
	return Fixture.At(32, 32);
}

uint32 EncodeSRGB8(float Linear)
{
	const float Encoded = Linear <= 0.0031308f ? Linear * 12.92f : 1.055f * std::pow(Linear, 1.0f / 2.4f) - 0.055f;
	return static_cast<uint32>(std::lround(Encoded * 255.0f));
}
} // namespace

TEST_CASE("Linear tonemapper is a clamped passthrough")
{
	SKIP_WITHOUT_TEST_DEVICE();
	bool bOk = false;
	const FPixel Pixel = RenderGreyBox(0.5f, 1.0f, FTonemapSettings{ETonemapper::Linear, 1.0f}, bOk);
	REQUIRE(bOk);
	CHECK(PixelNear(Pixel, 128, 128, 128));
}

TEST_CASE("Exposure scales the HDR scene colour before output")
{
	SKIP_WITHOUT_TEST_DEVICE();
	bool bOk = false;
	// 0.25 * 2 = 0.5
	FPixel Pixel = RenderGreyBox(0.25f, 1.0f, FTonemapSettings{ETonemapper::Linear, 2.0f}, bOk);
	REQUIRE(bOk);
	CHECK(PixelNear(Pixel, 128, 128, 128));

	// The scene buffer is HDR: a value of 8 survives shading and is brought back to 0.5 by exposure.
	Pixel = RenderGreyBox(1.0f, 8.0f, FTonemapSettings{ETonemapper::Linear, 0.0625f}, bOk);
	REQUIRE(bOk);
	CHECK(PixelNear(Pixel, 128, 128, 128));
}

TEST_CASE("Reinhard compresses highlights and applies the sRGB transfer function")
{
	SKIP_WITHOUT_TEST_DEVICE();
	bool bOk = false;
	const FPixel Mid = RenderGreyBox(0.5f, 1.0f, FTonemapSettings{ETonemapper::Reinhard, 1.0f}, bOk);
	REQUIRE(bOk);
	const uint32 ExpectedMid = EncodeSRGB8(0.5f / 1.5f);
	CHECK(std::abs(static_cast<int>(Mid.R) - static_cast<int>(ExpectedMid)) <= 3);

	const FPixel Bright = RenderGreyBox(1.0f, 6.0f, FTonemapSettings{ETonemapper::Reinhard, 1.0f}, bOk);
	REQUIRE(bOk);
	CHECK(Bright.R < 255);
	CHECK(Bright.R > Mid.R);
	CHECK(std::abs(static_cast<int>(Bright.R) - static_cast<int>(EncodeSRGB8(6.0f / 7.0f))) <= 3);
}

TEST_CASE("ACES maps black to black, is monotonic and never exceeds the display range")
{
	SKIP_WITHOUT_TEST_DEVICE();
	bool bOk = false;
	uint32 Previous = 0;
	for (const float Intensity : {0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 8.0f, 64.0f})
	{
		const FPixel Pixel = RenderGreyBox(1.0f, Intensity, FTonemapSettings{ETonemapper::ACES, 1.0f}, bOk);
		REQUIRE(bOk);
		if (Intensity == 0.0f)
		{
			CHECK(Pixel.R <= 1);
		}
		CHECK(Pixel.R >= Previous);
		Previous = Pixel.R;
	}
	CHECK(Previous >= 250);
}

namespace
{
const glm::vec3 SkyRed(1.0f, 0.0f, 0.0f);
const glm::vec3 SkyBlue(0.0f, 0.0f, 1.0f);

/** Red above the horizon, blue below. */
FHdrImage CreateRedBlueSky()
{
	FHdrImage Image = FHdrImage::CreateSolid(64, 32, SkyRed);
	for (uint32 Y = 16; Y < 32; ++Y)
	{
		for (uint32 X = 0; X < 64; ++X)
		{
			Image.SetPixel(X, Y, SkyBlue);
		}
	}
	return Image;
}

FEntity AddEnvironment(FRenderFixture& Fixture, FEnvironmentId Id, float Intensity = 1.0f, bool bBackground = true)
{
	const FEntity Entity = Fixture.Scene.CreateEntity("Environment");
	Fixture.Scene.GetRegistry().AddComponent<FEnvironmentComponent>(Entity,
																	FEnvironmentComponent{Id, Intensity, bBackground});
	return Entity;
}
} // namespace

TEST_CASE("Environment creation validates its input")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	CHECK(Fixture.Renderer->GetNumEnvironments() == 0);
	CHECK_FALSE(Fixture.Renderer->IsValidEnvironment(0));

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(Fixture.Renderer->CreateEnvironment(FHdrImage{}) == InvalidEnvironmentId);
	FLog::SetSink(nullptr);

	const FEnvironmentId Id = Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(32, 16, glm::vec3(1.0f)));
	CHECK(Id == 0);
	CHECK(Fixture.Renderer->IsValidEnvironment(Id));
	CHECK(Fixture.Renderer->GetNumEnvironments() == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The environment is drawn as the background and follows the camera orientation")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f));
	AddEnvironment(Fixture, Fixture.Renderer->CreateEnvironment(CreateRedBlueSky()));

	REQUIRE(Fixture.RenderAndRead());

	const FPixel Top = Fixture.At(32, 3);
	const FPixel Bottom = Fixture.At(32, 60);
	CHECK((Top.R > 230 && Top.B < 30));
	CHECK((Bottom.B > 230 && Bottom.R < 30));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Background can be disabled and invalid environments are ignored")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f));
	const glm::vec4 Clear = Fixture.Scene.GetRegistry().GetComponent<FCameraComponent>(Camera).ClearColor;
	const uint32 CameraClearR = static_cast<uint32>(std::lround(Clear.r * 255.0f));

	const FEntity Environment =
		AddEnvironment(Fixture, Fixture.Renderer->CreateEnvironment(CreateRedBlueSky()), 1.0f, false);
	REQUIRE(Fixture.RenderAndRead());
	CHECK(std::abs(static_cast<int>(Fixture.At(32, 3).R) - static_cast<int>(CameraClearR)) <= 2);

	Fixture.Scene.GetRegistry().GetComponent<FEnvironmentComponent>(Environment) =
		FEnvironmentComponent{InvalidEnvironmentId, 1.0f, true};
	REQUIRE(Fixture.RenderAndRead());
	CHECK(std::abs(static_cast<int>(Fixture.At(32, 3).R) - static_cast<int>(CameraClearR)) <= 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Switching environments at run time updates the output")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f));
	const FEntity Environment =
		AddEnvironment(Fixture, Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(16, 8, SkyRed)));
	const FEnvironmentId Blue = Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(16, 8, SkyBlue));

	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.At(32, 32).R > 230);

	Fixture.Scene.GetRegistry().GetComponent<FEnvironmentComponent>(Environment).EnvironmentId = Blue;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.At(32, 32).B > 230);
	CHECK(Fixture.At(32, 32).R < 10);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Diffuse image based lighting scales with environment radiance and intensity")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	const FEntity Environment = AddEnvironment(
		Fixture, Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(32, 16, glm::vec3(0.5f))), 1.0f, false);
	AddMaterialBox(Fixture, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f), 0.0f, 1.0f);

	REQUIRE(Fixture.RenderAndRead());
	const FPixel Base = Fixture.At(32, 32);
	// albedo 0.5 * radiance 0.5 = 0.25 diffuse, plus a small specular term from F0 = 0.04.
	CHECK(Base.R > 60);
	CHECK(Base.R < 85);

	Fixture.Scene.GetRegistry().GetComponent<FEnvironmentComponent>(Environment).Intensity = 2.0f;
	REQUIRE(Fixture.RenderAndRead());
	const FPixel Doubled = Fixture.At(32, 32);
	CHECK(Doubled.R > Base.R * 19 / 10);
	CHECK(Doubled.R < Base.R * 21 / 10);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Textures created after an environment is active still receive it")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	AddEnvironment(
		Fixture, Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(32, 16, glm::vec3(0.5f))), 1.0f, false);
	REQUIRE(Fixture.RenderAndRead());

	const FTextureId Texture =
		Fixture.Renderer->CreateTexture(FImageData::CreateSolid(2, 2, FColor8{255, 255, 255, 255}), false);
	const FEntity Box = AddMaterialBox(Fixture, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f), 0.0f, 1.0f);
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Box).TextureId = Texture;

	REQUIRE(Fixture.RenderAndRead());
	CHECK(Fixture.At(32, 32).R > 60);
	CHECK(Fixture.At(32, 32).R < 85);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Smooth metals reflect the environment")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 6.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	AddEnvironment(Fixture, Fixture.Renderer->CreateEnvironment(CreateRedBlueSky()), 1.0f, false);
	AddMaterialSphere(Fixture, 1.0f, 0.05f);

	REQUIRE(Fixture.RenderAndRead());

	const FPixel Top = Fixture.At(32, 22);
	const FPixel Bottom = Fixture.At(32, 42);
	CHECK((Top.R > 150 && Top.B < 50));
	CHECK((Bottom.B > 150 && Bottom.R < 50));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Rough metals blur the reflection")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 6.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	AddEnvironment(Fixture, Fixture.Renderer->CreateEnvironment(CreateRedBlueSky()), 1.0f, false);
	AddMaterialSphere(Fixture, 1.0f, 1.0f);

	REQUIRE(Fixture.RenderAndRead());

	// A rough surface mixes both halves of the sky even where a mirror would show a single colour.
	const FPixel Top = Fixture.At(32, 22);
	CHECK(Top.R > 40);
	CHECK(Top.B > 20);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/**
 * A 2x2x2 box standing on a floor, lit from above and slightly from +Z so its shadow falls towards -Z, seen from
 * a camera straight overhead (screen up = world -Z). The shadow of the box covers z from -1 to about -2.15.
 */
struct FShadowScene
{
	FRenderFixture Fixture;
	FEntity Light = NullEntity;
	FEntity Box = NullEntity;
	FEntity Floor = NullEntity;
	static constexpr float PixelsPerUnit = 4.62f; // 64 px across 2 * 12 * tan(30 degrees) world units

	bool Init(float SourceAngleDegrees)
	{
		if (!Fixture.Init() || !Fixture.Renderer->SetShadowMapSize(1024))
		{
			return false;
		}
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		const FEntity Camera = Fixture.AddCamera(glm::vec3(0.0f, 12.0f, 0.0f));
		Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Rotation =
			glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));

		Light = Fixture.AddLight();
		Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
			glm::angleAxis(glm::radians(-60.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Light).SourceAngleDegrees =
			SourceAngleDegrees;

		Floor = Fixture.Scene.CreateEntity("Floor");
		Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(
			Floor,
			FMeshRendererComponent{Fixture.Renderer->CreateMesh(FMeshPrimitives::CreatePlane(30.0f, 30.0f)),
								   glm::vec4(0.5f, 0.5f, 0.5f, 1.0f),
								   InvalidTextureId,
								   glm::vec2(1.0f),
								   0.0f,
								   1.0f});
		Box = Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(2.0f), glm::vec4(1.0f));
		return true;
	}

	/** Floor pixel at world (X, 0, Z) for the overhead camera. */
	FPixel FloorAt(float X, float Z) const
	{
		return Fixture.At(static_cast<uint32>(std::lround(32.0f + X * PixelsPerUnit)),
						  static_cast<uint32>(std::lround(32.0f + Z * PixelsPerUnit)));
	}
};
} // namespace

TEST_CASE("Objects cast shadows onto receivers on the side away from the light")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FShadowScene Scene;
	REQUIRE(Scene.Init(0.5f));
	REQUIRE(Scene.Fixture.RenderAndRead());

	const FPixel Lit = Scene.FloorAt(0.0f, 3.0f);
	CHECK(Lit.R > 90);						  // 0.5 albedo * cos(30 degrees) of the light
	CHECK(Scene.FloorAt(0.0f, -1.6f).R < 15); // inside the shadow
	CHECK(Scene.FloorAt(2.5f, -1.6f).R > 90); // beside the shadow
	CHECK(Scene.FloorAt(0.0f, -3.0f).R > 90); // beyond the shadow
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Shadows can be turned off per light, per caster, per receiver and globally")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FShadowScene Scene;
	REQUIRE(Scene.Init(0.5f));
	FRegistry& Registry = Scene.Fixture.Scene.GetRegistry();

	Registry.GetComponent<FDirectionalLightComponent>(Scene.Light).bCastShadows = false;
	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R > 90);
	Registry.GetComponent<FDirectionalLightComponent>(Scene.Light).bCastShadows = true;

	Registry.GetComponent<FMeshRendererComponent>(Scene.Box).bCastShadows = false;
	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R > 90);
	Registry.GetComponent<FMeshRendererComponent>(Scene.Box).bCastShadows = true;

	Registry.GetComponent<FMeshRendererComponent>(Scene.Floor).bReceiveShadows = false;
	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R > 90);
	Registry.GetComponent<FMeshRendererComponent>(Scene.Floor).bReceiveShadows = true;

	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R < 15);

	REQUIRE(Scene.Fixture.Renderer->SetShadowMapSize(0));
	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R > 90);

	REQUIRE(Scene.Fixture.Renderer->SetShadowMapSize(512));
	CHECK(Scene.Fixture.Renderer->GetShadowMapSize() == 512);
	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(Scene.FloorAt(0.0f, -1.6f).R < 15);
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A larger light source gives a wider penumbra")
{
	SKIP_WITHOUT_TEST_DEVICE();
	auto CountPenumbraPixels = [](float SourceAngle)
	{
		FShadowScene Scene;
		REQUIRE(Scene.Init(SourceAngle));
		REQUIRE(Scene.Fixture.RenderAndRead());
		const float Lit = static_cast<float>(Scene.FloorAt(0.0f, 3.0f).R);
		uint32 Partial = 0;
		// Walk up screen (towards -Z) through the shadow's far edge, where the box top casts at z about -2.15.
		for (uint32 Y = 2; Y < 27; ++Y)
		{
			const float Value = static_cast<float>(Scene.Fixture.At(32, Y).R);
			if (Value > Lit * 0.2f && Value < Lit * 0.8f)
			{
				++Partial;
			}
		}
		CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
		return Partial;
	};

	const uint32 Hard = CountPenumbraPixels(0.2f);
	const uint32 Soft = CountPenumbraPixels(30.0f);
	CHECK(Hard <= 2);
	CHECK(Soft >= 4);
	CHECK(Soft > Hard);
}

TEST_CASE("Shadows contact harden where the caster touches the receiver")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FShadowScene Scene;
	REQUIRE(Scene.Init(25.0f));
	REQUIRE(Scene.Fixture.RenderAndRead());
	const float Lit = static_cast<float>(Scene.FloorAt(0.0f, 3.0f).R);

	// The side edges of the shadow (x = +-1) are cast by the box's vertical edges: right next to the box the caster
	// touches the floor, further along it is higher above it. Count partially lit pixels across a row of the floor.
	auto PartialAcrossRow = [&](float Z)
	{
		const uint32 Row = static_cast<uint32>(std::lround(32.0f + Z * FShadowScene::PixelsPerUnit));
		uint32 Count = 0;
		for (uint32 X = 0; X < 64; ++X)
		{
			const float Value = static_cast<float>(Scene.Fixture.At(X, Row).R);
			if (Value > Lit * 0.15f && Value < Lit * 0.85f)
			{
				++Count;
			}
		}
		return Count;
	};
	CHECK(PartialAcrossRow(-2.05f) > PartialAcrossRow(-1.4f));
}

TEST_CASE("Very soft shadows do not make lit receivers shadow themselves")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FShadowScene Scene;
	REQUIRE(Scene.Init(45.0f));
	REQUIRE(Scene.Fixture.RenderAndRead());

	// Far from the box the floor must keep its full, unshadowed brightness even with a huge filter kernel.
	for (const glm::vec2 Point : {glm::vec2(0.0f, 4.0f), glm::vec2(-5.0f, 3.0f), glm::vec2(5.0f, -4.0f)})
	{
		CHECK(Scene.FloorAt(Point.x, Point.y).R >= 104);
	}
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/**
 * A floor with a 2x2x2 box on it, lit by constant ambient only (no light, so no shadows), seen from an elevated
 * camera. Every surface has the same albedo, so any brightness difference between two floor points is occlusion.
 */
struct FOcclusionScene
{
	FRenderFixture Fixture;
	FEntity Camera = NullEntity;
	FEntity Box = NullEntity;

	bool Init(float Radius = 1.0f)
	{
		if (!Fixture.Init())
		{
			return false;
		}
		Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
		FAmbientOcclusionSettings Settings;
		Settings.Radius = Radius;
		Fixture.Renderer->SetAmbientOcclusionSettings(Settings);

		Camera = Fixture.AddCamera(glm::vec3(0.0f, 7.0f, 7.0f));
		Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Rotation =
			glm::angleAxis(glm::radians(-45.0f), glm::vec3(1.0f, 0.0f, 0.0f));

		const FEntity Floor = Fixture.Scene.CreateEntity("Floor");
		Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(
			Floor,
			FMeshRendererComponent{Fixture.Renderer->CreateMesh(FMeshPrimitives::CreatePlane(30.0f, 30.0f)),
								   glm::vec4(0.5f, 0.5f, 0.5f, 1.0f),
								   InvalidTextureId,
								   glm::vec2(1.0f),
								   0.0f,
								   1.0f});
		Box = Fixture.AddBox(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(2.0f), glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));
		return true;
	}

	FPixel At(const glm::vec3& World) const
	{
		const glm::mat4 ViewProjection =
			Fixture.Scene.GetRegistry().GetComponent<FCameraComponent>(Camera).GetProjectionMatrix(1.0f) *
			glm::inverse(Fixture.Scene.GetWorldMatrix(Camera));
		const glm::vec4 Clip = ViewProjection * glm::vec4(World, 1.0f);
		const glm::vec3 Ndc = glm::vec3(Clip) / Clip.w;
		const float X = (Ndc.x * 0.5f + 0.5f) * 64.0f - 0.5f;
		const float Y = (0.5f - Ndc.y * 0.5f) * 64.0f - 0.5f;
		REQUIRE_MESSAGE((X >= 0.0f && X <= 63.0f && Y >= 0.0f && Y <= 63.0f), "test point is outside the image");
		return Fixture.At(static_cast<uint32>(std::lround(X)), static_cast<uint32>(std::lround(Y)));
	}
};

void SetOcclusionEnabled(FOcclusionScene& Scene, bool bEnabled)
{
	FAmbientOcclusionSettings Settings = Scene.Fixture.Renderer->GetAmbientOcclusionSettings();
	Settings.bEnabled = bEnabled;
	Scene.Fixture.Renderer->SetAmbientOcclusionSettings(Settings);
}
} // namespace

TEST_CASE("Ambient occlusion darkens creases between surfaces")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FOcclusionScene Scene;
	REQUIRE(Scene.Init());

	SetOcclusionEnabled(Scene, false);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 OpenWithout = Scene.At(glm::vec3(2.5f, 0.0f, 2.5f)).R;
	const uint32 CreaseWithout = Scene.At(glm::vec3(0.0f, 0.0f, 1.15f)).R;
	CHECK(OpenWithout > 100);
	CHECK(std::abs(static_cast<int>(OpenWithout) - static_cast<int>(CreaseWithout)) <= 2);

	SetOcclusionEnabled(Scene, true);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 OpenWith = Scene.At(glm::vec3(2.5f, 0.0f, 2.5f)).R;
	const uint32 CreaseWith = Scene.At(glm::vec3(0.0f, 0.0f, 1.15f)).R;
	CHECK(std::abs(static_cast<int>(OpenWith) - static_cast<int>(OpenWithout)) <= 4);
	CHECK(CreaseWith < OpenWith * 85 / 100);
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Ambient occlusion leaves flat and convex surfaces alone")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FOcclusionScene Scene;
	REQUIRE(Scene.Init());
	const std::vector<glm::vec3> Points = {
		glm::vec3(2.5f, 0.0f, 2.5f),
		glm::vec3(-2.5f, 0.0f, 2.0f),
		glm::vec3(0.0f, 0.0f, 4.0f), // flat floor
		glm::vec3(0.0f, 2.0f, 0.0f), // box top centre
	};

	SetOcclusionEnabled(Scene, false);
	REQUIRE(Scene.Fixture.RenderAndRead());
	std::vector<int> Reference;
	for (const glm::vec3& Point : Points)
	{
		Reference.push_back(static_cast<int>(Scene.At(Point).R));
	}

	SetOcclusionEnabled(Scene, true);
	REQUIRE(Scene.Fixture.RenderAndRead());
	for (size_t Index = 0; Index < Points.size(); ++Index)
	{
		CHECK(std::abs(static_cast<int>(Scene.At(Points[Index]).R) - Reference[Index]) <= 5);
	}
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Ambient occlusion does not halo across depth discontinuities")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FOcclusionScene Scene;
	REQUIRE(Scene.Init(1.0f));
	SetOcclusionEnabled(Scene, false);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const int Reference = static_cast<int>(Scene.At(glm::vec3(0.0f, 0.0f, -5.0f)).R);

	SetOcclusionEnabled(Scene, true);
	REQUIRE(Scene.Fixture.RenderAndRead());
	// Floor visible just past the far silhouette of the box, much further from the camera than the box itself.
	CHECK(std::abs(static_cast<int>(Scene.At(glm::vec3(0.0f, 0.0f, -5.0f)).R) - Reference) <= 8);
}

TEST_CASE("Ambient occlusion intensity and enable flag control its strength")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FOcclusionScene Scene;
	REQUIRE(Scene.Init());
	const glm::vec3 Crease(0.0f, 0.0f, 1.15f);

	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 Full = Scene.At(Crease).R;

	FAmbientOcclusionSettings Settings = Scene.Fixture.Renderer->GetAmbientOcclusionSettings();
	Settings.Intensity = 0.5f;
	Scene.Fixture.Renderer->SetAmbientOcclusionSettings(Settings);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 Half = Scene.At(Crease).R;

	Settings.Intensity = 0.0f;
	Scene.Fixture.Renderer->SetAmbientOcclusionSettings(Settings);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 None = Scene.At(Crease).R;

	CHECK(Full < Half);
	CHECK(Half < None);
	CHECK(None > 100);
}

TEST_CASE("Ambient occlusion survives render target resizes")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FOcclusionScene Scene;
	REQUIRE(Scene.Init());
	const glm::vec3 Crease(0.0f, 0.0f, 1.15f);
	REQUIRE(Scene.Fixture.RenderAndRead());
	const uint32 Reference = Scene.At(Crease).R;

	// Render at a different size, then return to the original one.
	nvrhi::TextureHandle Large = Scene.Fixture.Device->CreateRenderTarget(96, 80, nvrhi::Format::RGBA8_UNORM, "Large");
	REQUIRE(Large);
	REQUIRE(Scene.Fixture.Renderer->Render(Scene.Fixture.Scene, Large));
	std::vector<uint8> LargePixels;
	REQUIRE(Scene.Fixture.Device->ReadbackTexture(Large, LargePixels));
	CHECK(LargePixels.size() == 96u * 80u * 4u);

	REQUIRE(Scene.Fixture.RenderAndRead());
	CHECK(std::abs(static_cast<int>(Scene.At(Crease).R) - static_cast<int>(Reference)) <= 2);
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A render view draws the scene from a camera that is not in the scene")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddLight();
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));

	// No camera entity at all: without a view nothing is drawn, with one the box is.
	CHECK_FALSE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(PixelNear(Fixture.At(2, 2), ClearR, ClearG, ClearB));

	// The scene's own camera looks away from the box; the view still wins, with its own clear colour.
	const FEntity Away = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Away).Rotation =
		glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	View.Camera.ClearColor = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(PixelNear(Fixture.At(2, 2), 0, 0, 255));

	// Without the view the scene camera is used again: it sees only its clear colour.
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The pick matrix maps one pixel of the view onto the whole clip square")
{
	const glm::uvec2 ViewSize(300, 200);
	const glm::mat4 Pick = MakePickMatrix(ViewSize, glm::uvec2(10, 20));
	// Normalised device coordinates of points of pixel (10, 20); y points up while rows count down.
	const auto ToNdc = [](float X, float Y)
	{ return glm::vec4(2.0f * X / 300.0f - 1.0f, 1.0f - 2.0f * Y / 200.0f, 0.5f, 1.0f); };
	const auto Near = [](const glm::vec4& A, const glm::vec2& B)
	{ return std::abs(A.x / A.w - B.x) < 1e-4f && std::abs(A.y / A.w - B.y) < 1e-4f; };
	CHECK(Near(Pick * ToNdc(10.5f, 20.5f), glm::vec2(0.0f, 0.0f)));
	CHECK(Near(Pick * ToNdc(10.0f, 20.0f), glm::vec2(-1.0f, 1.0f)));
	CHECK(Near(Pick * ToNdc(11.0f, 21.0f), glm::vec2(1.0f, -1.0f)));
	// It works before the divide by w, and leaves depth alone.
	const glm::vec4 Scaled = Pick * (ToNdc(10.5f, 20.0f) * 3.0f);
	CHECK(Near(Scaled, glm::vec2(0.0f, 1.0f)));
	CHECK(Scaled.z == doctest::Approx(1.5f));
	CHECK(Scaled.w == doctest::Approx(3.0f));
}

TEST_CASE("Picking finds the mesh visible at a pixel, to the pixel")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// A 300x200 view from z = 5 (60 degree vertical field of view): the unit box's front face, 4.5 m away, covers
	// 19.245 pixels either side of the centre (150, 100).
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	const glm::uvec2 ViewSize(300, 200);
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	FRenderer& Renderer = *Fixture.Renderer;
	const FScene& Scene = Fixture.Scene;

	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 100.0f)) == Box);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(131.2f, 100.0f)) == Box);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(130.9f, 100.0f)).IsNull());
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(168.0f, 100.0f)) == Box);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(169.0f, 100.0f)).IsNull());
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 81.0f)) == Box);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 80.0f)).IsNull());
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 118.0f)) == Box);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 119.0f)).IsNull());

	// Up is up: a box above the first, placed through a parent, is found in the upper half of the image only.
	const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position = glm::vec3(0.0f, 1.5f, 0.0f);
	const FEntity Upper = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.Scene.SetParent(Upper, Parent);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 42.0f)) == Upper);
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(150.0f, 158.0f)).IsNull());

	// A mirrored quad facing the camera is picked like any other (its triangles turn clockwise on screen).
	const FMeshId Quad = Renderer.CreateMesh(FMeshPrimitives::CreatePlane(1.0f, 1.0f));
	const FEntity Mirrored = Fixture.Scene.CreateEntity("Mirrored");
	FTransformComponent& MirroredTransform = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Mirrored);
	MirroredTransform.Position = glm::vec3(-1.5f, 0.0f, 0.0f);
	MirroredTransform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	MirroredTransform.Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
	Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Mirrored, FMeshRendererComponent{Quad});
	CHECK(Renderer.Pick(Scene, View, ViewSize, glm::vec2(92.0f, 100.0f)) == Mirrored);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Picking finds the nearest mesh, whatever the draw order")
{
	for (const bool bNearFirst : {true, false})
	{
		REQUIRE_RENDER_FIXTURE(Fixture);
		FRenderView View;
		View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
		const glm::uvec2 ViewSize(300, 200);
		FEntity Near;
		FEntity Far;
		if (bNearFirst)
		{
			Near = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
			Far = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -3.0f), glm::vec3(3.0f), glm::vec4(1.0f));
		}
		else
		{
			Far = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -3.0f), glm::vec3(3.0f), glm::vec4(1.0f));
			Near = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
		}
		CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(150.0f, 100.0f)) == Near);
		// Around the near box the far one shows (its front face covers 40 pixels either side of the centre).
		CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(150.0f, 70.0f)) == Far);
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
}

TEST_CASE("Picking skips faces turned away, like rendering does")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	const glm::uvec2 ViewSize(64, 64);
	const FEntity Plane = Fixture.Scene.CreateEntity("Plane");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.AddComponent<FMeshRendererComponent>(
		Plane, FMeshRendererComponent{Fixture.Renderer->CreateMesh(FMeshPrimitives::CreatePlane(2.0f, 2.0f))});
	FTransformComponent& Transform = Registry.GetComponent<FTransformComponent>(Plane);

	// Facing the camera (+Y turned to +Z), then away from it.
	Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(32.0f, 32.0f)) == Plane);
	Transform.Rotation = glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(32.0f, 32.0f)).IsNull());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Picking outside the image or without meshes finds nothing")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	FRenderer& Renderer = *Fixture.Renderer;
	const glm::uvec2 ViewSize(64, 64);

	// An entity whose mesh id is not valid is not drawn, so it cannot be picked either.
	const FEntity Broken = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Broken).MeshId = InvalidMeshId;
	CHECK(Renderer.Pick(Fixture.Scene, View, ViewSize, glm::vec2(32.0f, 32.0f)).IsNull());

	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(4.0f), glm::vec4(1.0f));
	CHECK(Renderer.Pick(Fixture.Scene, View, ViewSize, glm::vec2(32.0f, 32.0f)) == Box);
	CHECK(Renderer.Pick(Fixture.Scene, View, ViewSize, glm::vec2(-0.5f, 32.0f)).IsNull());
	CHECK(Renderer.Pick(Fixture.Scene, View, ViewSize, glm::vec2(32.0f, 64.0f)).IsNull());
	CHECK(Renderer.Pick(Fixture.Scene, View, ViewSize, glm::vec2(std::nanf(""), 32.0f)).IsNull());
	CHECK(Renderer.Pick(Fixture.Scene, View, glm::uvec2(0, 64), glm::vec2(0.0f, 0.0f)).IsNull());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Offscreen frames ended with EndOffscreenFrame can be rendered one after another without limit")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.AddLight();
	Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));
	// More frames than any per frame resource has versions (the view constants have 16).
	for (int32 Frame = 0; Frame < 40; ++Frame)
	{
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
		Fixture.Device->EndOffscreenFrame();
	}
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** The fixture's view from z = 5: the unit box at the origin covers pixels 26 to 37 of the 64x64 target. */
FRenderView MakeOutlineView(std::vector<FEntity> Outlined)
{
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	View.Outlined = std::move(Outlined);
	View.OutlineColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	View.OutlineWidth = 2;
	return View;
}
} // namespace

TEST_CASE("An outline of the given width is drawn around an outlined entity's silhouette")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddLight();
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));
	const FRenderView View = MakeOutlineView({Box});
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));

	// Two pixels wide on every side, outside the silhouette; the box itself and the rest are untouched.
	for (const uint32 Outside : {24u, 25u, 38u, 39u})
	{
		CHECK(PixelNear(Fixture.At(Outside, 32), 0, 255, 0));
		CHECK(PixelNear(Fixture.At(32, Outside), 0, 255, 0));
	}
	CHECK(PixelNear(Fixture.At(23, 32), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(40, 32), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(32, 32), 138, 69, 28));
	CHECK(PixelNear(Fixture.At(26, 32), 138, 69, 28));
	CHECK(PixelNear(Fixture.At(2, 2), ClearR, ClearG, ClearB));

	// Without outlined entities (or with a width of 0) nothing is drawn.
	for (const bool bEmptyList : {true, false})
	{
		FRenderView Plain = MakeOutlineView(bEmptyList ? std::vector<FEntity>{} : std::vector<FEntity>{Box});
		Plain.OutlineWidth = 0;
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &Plain));
		REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
		CHECK(PixelNear(Fixture.At(25, 32), ClearR, ClearG, ClearB));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Outlines show through what hides the outlined entity, and skip entities without meshes")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddLight();
	const FEntity Hidden = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(0.5f, 0.25f, 0.1f, 1.0f));
	// A bigger box in front covers pixels 14 to 50.
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(2.0f), glm::vec4(0.2f, 0.2f, 0.8f, 1.0f));
	const FEntity Empty = Fixture.Scene.CreateEntity("Empty");
	const FRenderView View = MakeOutlineView({Empty, Hidden, FEntity{999, 0}});
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(25, 32), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(38, 32), 0, 255, 0));
	// Inside the hidden box's silhouette the front box shows.
	const FPixel Front = Fixture.At(32, 32);
	CHECK(Front.B > Front.R);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Outline colours come out the same on sRGB targets")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	FRenderView View = MakeOutlineView({Box});
	View.OutlineColor = glm::vec4(0.5f, 0.25f, 1.0f, 1.0f);
	for (const nvrhi::Format Format : {nvrhi::Format::RGBA8_UNORM, nvrhi::Format::SRGBA8_UNORM})
	{
		nvrhi::TextureHandle Target = Fixture.Device->CreateRenderTarget(Size, Size, Format, "OutlineTarget");
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Target, &View));
		REQUIRE(Fixture.Device->ReadbackTexture(Target, Fixture.Pixels));
		CHECK(PixelNear(Fixture.At(25, 32), 128, 64, 255));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

namespace
{
/** White all over, with nothing in the left half's alpha and everything in the right half's. */
FTextureId CreateHalfTexture(FRenderFixture& Fixture)
{
	FImageData Image = FImageData::CreateSolid(64, 64, FColor8{255, 255, 255, 255});
	for (uint32 Y = 0; Y < Image.Height; ++Y)
	{
		for (uint32 X = 0; X < Image.Width / 2; ++X)
		{
			Image.SetPixel(X, Y, FColor8{255, 255, 255, 0});
		}
	}
	const FTextureId Texture = Fixture.Renderer->CreateTexture(Image, false, true);
	REQUIRE(Fixture.Renderer->IsValidTexture(Texture));
	return Texture;
}

constexpr glm::vec4 Red(1.0f, 0.0f, 0.0f, 1.0f);
constexpr glm::vec4 Green(0.0f, 1.0f, 0.0f, 1.0f);
constexpr glm::vec4 Blue(0.0f, 0.0f, 1.0f, 1.0f);
} // namespace

TEST_CASE("Cutout surfaces are absent where alpha is below the cutoff, with and without the depth pre-pass")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, -5.0f), glm::vec3(30.0f, 30.0f, 1.0f), Red);
	// Covers pixels 18 to 45. Its left half is a hole.
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f), Green);
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);
	Renderer.TextureId = CreateHalfTexture(Fixture);

	for (const bool bPrepass : {true, false})
	{
		CAPTURE(bPrepass);
		FAmbientOcclusionSettings Occlusion;
		Occlusion.bEnabled = bPrepass;
		Fixture.Renderer->SetAmbientOcclusionSettings(Occlusion);
		Renderer.AlphaMode = EAlphaMode::Opaque;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(24, 32), 0, 255, 0, 2));

		Renderer.AlphaMode = EAlphaMode::Cutout;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(24, 32), 255, 0, 0, 2));
		CHECK(PixelNear(Fixture.At(40, 32), 0, 255, 0, 2));
		CHECK(PixelNear(Fixture.At(10, 32), 255, 0, 0, 2));

		// The colour's alpha counts too, and a cutoff of 0 leaves nothing out.
		Renderer.BaseColor.a = 0.4f;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(40, 32), 255, 0, 0, 2));
		Renderer.AlphaCutoff = 0.0f;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(24, 32), 0, 255, 0, 2));
		Renderer.BaseColor.a = 1.0f;
		Renderer.AlphaCutoff = 0.5f;

		// With its back drawn too, the far side of the box shows through the hole. U runs up that side, so its own
		// hole is the lower half.
		Renderer.bDoubleSided = true;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.At(24, 26).G > 200);
		CHECK(Fixture.At(24, 26).R < 5);
		CHECK(PixelNear(Fixture.At(24, 38), 255, 0, 0, 2));
		Renderer.bDoubleSided = false;
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Blended surfaces mix with what is behind them, the farthest first whatever order they were made in")
{
	for (const bool bNearestFirst : {true, false})
	{
		CAPTURE(bNearestFirst);
		REQUIRE_RENDER_FIXTURE(Fixture);
		Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
		Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
		const auto AddPane = [&](float Z, const glm::vec4& Color, float Alpha)
		{
			const FEntity Pane = Fixture.AddBox(glm::vec3(0.0f, 0.0f, Z), glm::vec3(2.0f, 2.0f, 0.1f), Color);
			GetMeshRenderer(Fixture, Pane).BaseColor.a = Alpha;
			GetMeshRenderer(Fixture, Pane).AlphaMode = EAlphaMode::Blend;
			return Pane;
		};
		const auto AddWall = [&] { Fixture.AddBox(glm::vec3(0.0f, 0.0f, -5.0f), glm::vec3(30.0f, 30.0f, 1.0f), Red); };
		FEntity Near;
		if (bNearestFirst)
		{
			Near = AddPane(1.0f, Green, 0.5f);
			AddPane(0.0f, Blue, 0.5f);
			AddWall();
		}
		else
		{
			AddWall();
			AddPane(0.0f, Blue, 0.5f);
			Near = AddPane(1.0f, Green, 0.5f);
		}
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(32, 32), 64, 128, 64, 2));
		CHECK(Fixture.At(32, 32).A == 255);

		// The alpha of a solid surface is ignored.
		GetMeshRenderer(Fixture, Near).AlphaMode = EAlphaMode::Opaque;
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(32, 32), 0, 255, 0, 2));
		CHECK(Fixture.At(32, 32).A == 255);

		// Solid surfaces in front hide blended ones.
		GetMeshRenderer(Fixture, Near).AlphaMode = EAlphaMode::Blend;
		Fixture.AddBox(glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.5f), glm::vec4(1.0f));
		REQUIRE(Fixture.RenderAndRead());
		CHECK(PixelNear(Fixture.At(32, 32), 255, 255, 255, 2));
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
}

TEST_CASE("Blended meshes with broken transforms do not disturb the others")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	const float NotANumber = std::numeric_limits<float>::quiet_NaN();
	for (int32 Index = 0; Index < 40; ++Index)
	{
		// The whole ones are a stack of panes, farther and farther away. The last one made is the nearest.
		const bool bBroken = Index % 3 == 1;
		const float Z = -static_cast<float>(40 - Index) * 0.1f;
		const FEntity Pane = Fixture.AddBox(
			glm::vec3(0.0f, 0.0f, bBroken ? NotANumber : Z), glm::vec3(4.0f, 4.0f, 0.01f), Index == 39 ? Green : Red);
		GetMeshRenderer(Fixture, Pane).AlphaMode = EAlphaMode::Blend;
	}
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), 0, 255, 0, 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Double sided surfaces show their back, lit as a surface facing the other way")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	Fixture.AddCamera(glm::vec3(0.0f, 0.0f, 5.0f));
	const FEntity Light = Fixture.AddLight();
	// From the right, so that bumps facing left and right are lit differently.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
		glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	const FMeshId PlaneMesh = Fixture.Renderer->CreateMesh(FMeshPrimitives::CreatePlane(2.0f, 2.0f));
	const FEntity Plane = Fixture.Scene.CreateEntity("Plane");
	Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(
		Plane, FMeshRendererComponent{PlaneMesh, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f)});
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Plane);
	FTransformComponent& Transform = Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Plane);
	const glm::quat TowardCamera = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	const glm::quat AwayFromCamera = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f)) * TowardCamera;
	const auto Measure = [&]
	{
		REQUIRE(Fixture.RenderAndRead());
		return static_cast<int32>(Fixture.At(32, 32).R);
	};

	Transform.Rotation = AwayFromCamera;
	REQUIRE(Fixture.RenderAndRead());
	CHECK(PixelNear(Fixture.At(32, 32), ClearR, ClearG, ClearB));

	// A normal map that leans towards +U, which is right on the front and left on the back. A bump seen from behind
	// is a dent, so both lean the same way on screen.
	for (const bool bNormalMap : {false, true})
	{
		CAPTURE(bNormalMap);
		Renderer.NormalTextureId =
			bNormalMap ? CreateSolidTexture(Fixture, FColor8{218, 128, 218, 255}) : InvalidTextureId;
		Renderer.bDoubleSided = false;
		Transform.Rotation = TowardCamera;
		Transform.Scale = glm::vec3(1.0f);
		const int32 Front = Measure();
		CHECK(Front > 60);
		Renderer.bDoubleSided = true;
		CHECK(std::abs(Measure() - Front) <= 1);
		Transform.Rotation = AwayFromCamera;
		CHECK(std::abs(Measure() - Front) <= 1);
	}

	// Mirrored, the front is still the front.
	Renderer.NormalTextureId = InvalidTextureId;
	Transform.Rotation = TowardCamera;
	const int32 Front = Measure();
	Transform.Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
	CHECK(std::abs(Measure() - Front) <= 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Holes and surfaces that are more see-through than the cutoff cast no shadow")
{
	SKIP_WITHOUT_TEST_DEVICE();
	FShadowScene Scene;
	REQUIRE(Scene.Init(0.5f));
	FMeshRendererComponent& Box = GetMeshRenderer(Scene.Fixture, Scene.Box);
	const auto IsShadowed = [&]
	{
		REQUIRE(Scene.Fixture.RenderAndRead());
		const int32 Floor = Scene.FloorAt(0.0f, -1.6f).R;
		CHECK((Floor < 15 || Floor > 90));
		return Floor < 15;
	};
	for (const EAlphaMode Mode : {EAlphaMode::Cutout, EAlphaMode::Blend})
	{
		CAPTURE(static_cast<int32>(Mode));
		Box.AlphaMode = Mode;
		Box.BaseColor.a = 0.6f;
		CHECK(IsShadowed());
		Box.BaseColor.a = 0.4f;
		CHECK_FALSE(IsShadowed());
		Box.AlphaCutoff = 0.3f;
		CHECK(IsShadowed());
		Box.AlphaCutoff = 0.5f;
	}
	Box.AlphaMode = EAlphaMode::Opaque;
	CHECK(IsShadowed());
	CHECK(Scene.Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Clicks go through holes and invisible parts, and land on the back of double sided surfaces")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	const FEntity Wall = Fixture.AddBox(glm::vec3(0.0f, 0.0f, -5.0f), glm::vec3(30.0f, 30.0f, 1.0f), Red);
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(2.0f), Green);
	FMeshRendererComponent& Renderer = GetMeshRenderer(Fixture, Box);
	Renderer.TextureId = CreateHalfTexture(Fixture);
	const auto PickAt = [&](float X, float Y = 32.5f)
	{ return Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(64, 64), glm::vec2(X, Y)); };

	CHECK(PickAt(24.5f) == Box);
	for (const EAlphaMode Mode : {EAlphaMode::Cutout, EAlphaMode::Blend})
	{
		CAPTURE(static_cast<int32>(Mode));
		Renderer.AlphaMode = Mode;
		CHECK(PickAt(24.5f) == Wall);
		CHECK(PickAt(40.5f) == Box);
	}
	// However faint, what can be seen can be picked.
	Renderer.BaseColor.a = 0.05f;
	CHECK(PickAt(40.5f) == Box);
	// The inside of the far side, through the hole. U runs up that side, so its own hole is the lower half.
	Renderer.BaseColor.a = 1.0f;
	CHECK(PickAt(24.5f, 26.5f) == Wall);
	Renderer.bDoubleSided = true;
	CHECK(PickAt(24.5f, 26.5f) == Box);
	CHECK(PickAt(24.5f, 38.5f) == Wall);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Outlines follow the holes of cutout surfaces")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// Covers pixels 26 to 37, of which the left half, up to 31, is a hole.
	const FEntity Box = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), Red);
	GetMeshRenderer(Fixture, Box).TextureId = CreateHalfTexture(Fixture);
	GetMeshRenderer(Fixture, Box).AlphaMode = EAlphaMode::Cutout;
	const FRenderView View = MakeOutlineView({Box});
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(PixelNear(Fixture.At(39, 32), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(31, 32), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(30, 32), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(29, 32), ClearR, ClearG, ClearB));
	CHECK(PixelNear(Fixture.At(25, 32), ClearR, ClearG, ClearB));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("World bounds enclose the listed entities' meshes as drawn")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	FRenderer& Renderer = *Fixture.Renderer;
	const FEntity Scaled = Fixture.AddBox(glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(2.0f), glm::vec4(1.0f));
	const FEntity Entities[] = {Scaled};
	std::optional<FBounds> Bounds = Renderer.GetWorldBounds(Fixture.Scene, Entities);
	REQUIRE(Bounds.has_value());
	CHECK(glm::length(Bounds->Min - glm::vec3(0.0f, -1.0f, -1.0f)) < 1e-4f);
	CHECK(glm::length(Bounds->Max - glm::vec3(2.0f, 1.0f, 1.0f)) < 1e-4f);

	// Turned 45 degrees about Y, the unit box reaches sqrt(1/2) along X and Z; a parent moves it.
	const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position = glm::vec3(0.0f, 5.0f, 0.0f);
	const FEntity Turned = Fixture.AddBox(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Turned).Rotation =
		glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Scene.SetParent(Turned, Parent);
	const FEntity Both[] = {Scaled, Turned, Parent, FEntity{999, 0}};
	Bounds = Renderer.GetWorldBounds(Fixture.Scene, Both);
	REQUIRE(Bounds.has_value());
	CHECK(Bounds->Min.x == doctest::Approx(-std::sqrt(0.5f)));
	CHECK(Bounds->Max.y == doctest::Approx(5.5f));
	CHECK(Bounds->Max.x == doctest::Approx(2.0f));

	const FEntity Nothing[] = {Parent};
	CHECK_FALSE(Renderer.GetWorldBounds(Fixture.Scene, Nothing).has_value());
	CHECK_FALSE(Renderer.GetWorldBounds(Fixture.Scene, {}).has_value());
}
