#include "RenderFixture.h"

#include "Core/Particles.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>

// The fog of a scene (FFogComponent), seen from the origin down -Z: in front of black boxes, where there is nothing but
// it, and in front of the background.

namespace
{
struct FFoggyScene
{
	FRenderFixture& Fixture;
	FEntity Camera;
	FEntity Fog;

	explicit FFoggyScene(FRenderFixture& InFixture) : Fixture(InFixture)
	{
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		Camera = Fixture.AddCamera(glm::vec3(0.0f));
		Fog = Fixture.Scene.CreateEntity("Fog");
		FFogComponent& Component = Fixture.Scene.GetRegistry().AddComponent<FFogComponent>(Fog);
		Component.Color = glm::vec3(0.8f, 0.4f, 0.2f);
		Component.Density = 0.01f;
		Component.HeightFalloff = 0.0f;
		Component.SunGlow = 0.0f;
	}

	FFogComponent& GetFog() const { return Fixture.Scene.GetRegistry().GetComponent<FFogComponent>(Fog); }

	FTransformComponent& GetTransform(FEntity Entity) const
	{
		return Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Entity);
	}

	/** A black box whose front is so far in front of the camera, as large in the image as any other. */
	FEntity AddBlackBox(float Distance) const
	{
		const glm::vec4 Black(0.0f, 0.0f, 0.0f, 1.0f);
		return Fixture.AddBox(
			glm::vec3(0.0f, 0.0f, -Distance - 0.5f), glm::vec3(0.5f * Distance, 0.5f * Distance, 1.0f), Black);
	}

	void Render() const
	{
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}

	/** True if the pixel is Behind with so much of the fog's colour over it. */
	bool IsFogged(const FPixel& Pixel, float Amount, const glm::vec3& Behind = glm::vec3(0.0f)) const
	{
		const glm::ivec3 Color(glm::mix(Behind, GetFog().Color, Amount) * 255.0f + 0.5f);
		CAPTURE(static_cast<int32>(Pixel.R));
		CAPTURE(Color.r);
		const bool bNear = PixelNear(Pixel, Color.r, Color.g, Color.b, 3);
		CHECK(bNear);
		return bNear;
	}
};

/** How much of the fog's colour something has that far away in fog of this density. */
float GetAmount(float Density, float Distance)
{
	return 1.0f - std::exp(-Density * Distance);
}
} // namespace

TEST_CASE("What is farther away has more of the fog's colour, and the sky nothing else")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FFoggyScene Scene(Fixture);
	const FEntity Box = Scene.AddBlackBox(20.0f);
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 20.0f)));
	CHECK(Scene.IsFogged(Fixture.At(2, 2), 1.0f));

	Fixture.Scene.DestroyEntity(Box);
	Scene.AddBlackBox(100.0f);
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 100.0f)));

	// It is not lit, and covers what is.
	Fixture.AddLight();
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 100.0f), glm::vec3(0.04f * 0.5f)));

	// It begins somewhere, and hides no more than it may.
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	Scene.GetFog().StartDistance = 60.0f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 40.0f), glm::vec3(0.02f)));
	Scene.GetFog().StartDistance = 200.0f;
	Scene.GetFog().MaxOpacity = 0.25f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), 0.0f, glm::vec3(0.02f)));
	CHECK(Scene.IsFogged(Fixture.At(2, 2), 0.25f, glm::vec3(0.05f, 0.06f, 0.08f)));
}

TEST_CASE("Fog is denser further down")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FFoggyScene Scene(Fixture);
	Scene.GetFog().HeightFalloff = 0.1f;
	Scene.AddBlackBox(50.0f);
	Scene.Render();
	// The camera and the middle of the box are at the fog's height.
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 50.0f)));
	const FPixel Above = Fixture.At(32, 22);
	const FPixel Below = Fixture.At(32, 42);
	CHECK(Above.R + 20 < Below.R);
	// The sky is clear above, and hidden where the ground would be.
	CHECK(Fixture.At(2, 0).R < 120);
	CHECK(Scene.IsFogged(Fixture.At(2, 62), 1.0f));

	// As the camera or the fog moves up or down, by the exponent of it.
	Scene.GetTransform(Scene.Fog).Position.y = -10.0f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f * std::exp(-1.0f), 50.0f)));
	Scene.GetTransform(Scene.Fog).Position.y = 10.0f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f * std::exp(1.0f), 50.0f)));

	// Straight up and down, over the whole way: the density is that of the heights in between.
	Scene.GetTransform(Scene.Fog).Position.y = 0.0f;
	const glm::vec4 Black(0.0f, 0.0f, 0.0f, 1.0f);
	Fixture.AddBox(glm::vec3(0.0f, 20.5f, 0.0f), glm::vec3(10.0f, 1.0f, 10.0f), Black);
	Scene.GetTransform(Scene.Camera).Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), 1.0f - std::exp(-0.01f * (1.0f - std::exp(-2.0f)) / 0.1f)));

	// However far up or down, there are colours to show.
	for (const float Height : {-1e6f, 1e6f})
	{
		Scene.GetTransform(Scene.Fog).Position.y = Height;
		Scene.Render();
		CHECK(Scene.IsFogged(Fixture.At(32, 32), Height > 0.0f ? 1.0f : 0.0f));
	}
}

TEST_CASE("Fog glows around the sun")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FFoggyScene Scene(Fixture);
	// It shines along +Z, at the camera.
	const FEntity Sun = Fixture.AddLight(true);
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Sun).Color = glm::vec3(0.0f, 0.0f, 1.0f);
	Fixture.Scene.GetRegistry().GetComponent<FDirectionalLightComponent>(Sun).Intensity = 2.0f;
	Scene.GetFog().SunGlow = 0.25f;
	Scene.Render();
	CHECK(PixelNear(Fixture.At(32, 32), 204, 102, 51 + 127, 3));
	// 30 degrees beside it there is a third of that.
	CHECK(PixelNear(Fixture.At(0, 32), 204, 102, 51 + 40, 6));
	Fixture.Scene.DestroyEntity(Sun);
	Fixture.AddLight();
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), 1.0f));
}

TEST_CASE("Glass, particles and environments are in the fog too")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FFoggyScene Scene(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	const float Amount = GetAmount(0.01f, 50.0f);

	// Black glass that hides half of what is behind it: half of it is as black boxes are there.
	const FEntity Glass = Scene.AddBlackBox(50.0f);
	FMeshRendererComponent& Material = Registry.GetComponent<FMeshRendererComponent>(Glass);
	Material.AlphaMode = EAlphaMode::Blend;
	Material.BaseColor.a = 0.5f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), 0.5f * Amount + 0.5f));
	Fixture.Scene.DestroyEntity(Glass);

	const FEntity Smoke = Fixture.Scene.CreateEntity("Smoke");
	FParticleSystemComponent& System = Registry.AddComponent<FParticleSystemComponent>(Smoke);
	System.StartColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	System.EndColor = System.StartColor;
	System.TextureId = Fixture.Renderer->CreateTexture(FImageData::CreateSolid(2, 2, FColor8{255, 255, 255, 255}));
	FParticle& Particle = System.Particles.emplace_back();
	Particle.Position = glm::vec3(0.0f, 0.0f, -50.0f);
	Particle.Size = 20.0f;
	Particle.Age = 1.0f;
	Particle.Lifetime = 2.0f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), Amount));

	// Those that add light add less of it.
	System.Blend = EParticleBlend::Additive;
	System.StartColor = glm::vec4(0.0f, 0.5f, 0.0f, 1.0f);
	System.EndColor = System.StartColor;
	Scene.Render();
	CHECK(PixelNear(Fixture.At(32, 32), 204, 102 + static_cast<int32>(127.0f * (1.0f - Amount)), 51, 4));
	Fixture.Scene.DestroyEntity(Smoke);

	FHdrImage White;
	White.Width = 8;
	White.Height = 4;
	White.Pixels.assign(32, glm::vec3(1.0f));
	const FEntity Sky = Fixture.Scene.CreateEntity("Sky");
	Registry.AddComponent<FEnvironmentComponent>(Sky).EnvironmentId = Fixture.Renderer->CreateEnvironment(White);
	Scene.GetFog().MaxOpacity = 0.5f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(2, 2), 0.5f, glm::vec3(1.0f)));
	// One that only gives light leaves the background the camera's.
	Registry.GetComponent<FEnvironmentComponent>(Sky).bDrawBackground = false;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(2, 2), 0.5f, glm::vec3(0.05f, 0.06f, 0.08f)));
}

TEST_CASE("Fog of no density and numbers that make no sense")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FFoggyScene Scene(Fixture);
	Scene.AddBlackBox(50.0f);
	for (const float Density : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()})
	{
		Scene.GetFog().Density = Density;
		Scene.Render();
		CHECK(PixelNear(Fixture.At(32, 32), 0, 0, 0));
		CHECK(PixelNear(Fixture.At(2, 2), ClearR, ClearG, ClearB));
	}
	Scene.GetFog().Density = 0.01f;
	Scene.GetFog().MaxOpacity = 0.0f;
	Scene.Render();
	CHECK(PixelNear(Fixture.At(2, 2), ClearR, ClearG, ClearB));
	// As one would set them to see what they do.
	Scene.GetFog().MaxOpacity = 7.0f;
	Scene.GetFog().HeightFalloff = -3.0f;
	Scene.GetFog().StartDistance = -10.0f;
	Scene.Render();
	CHECK(Scene.IsFogged(Fixture.At(32, 32), GetAmount(0.01f, 50.0f)));
}
