#include "GraphicsTestUtils.h"

#include "Core/Scene.h"
#include "Graphics/Renderer.h"

#include <glm/gtc/quaternion.hpp>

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
		MESSAGE("No Vulkan device available - skipped");                                                               \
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
