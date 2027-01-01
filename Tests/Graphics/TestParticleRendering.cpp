#include "RenderFixture.h"

#include "Core/Particles.h"
#include "Core/Trails.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <vector>

// How particles look (TestParticles.cpp has how they move): in front of a camera 10 m away from the origin, where a
// metre is 5.5 pixels, in a black room without light.

namespace
{
constexpr float CameraDistance = 10.0f;

struct FParticleRoom
{
	FRenderFixture& Fixture;
	FEntity Camera;
	/** White and solid, so that particles are squares of their colour. */
	FTextureId White = InvalidTextureId;

	explicit FParticleRoom(FRenderFixture& InFixture) : Fixture(InFixture)
	{
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
		Camera = Fixture.AddCamera(glm::vec3(0.0f, 0.0f, CameraDistance));
		Get<FCameraComponent>(Camera).ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		White = Fixture.Renderer->CreateTexture(FImageData::CreateSolid(2, 2, FColor8{255, 255, 255, 255}));
	}

	template <typename ComponentType>
	ComponentType& Get(FEntity Entity) const
	{
		return Fixture.Scene.GetRegistry().GetComponent<ComponentType>(Entity);
	}

	/** One that has a particle of Size, 1 second into a life of 2. */
	FEntity AddParticle(const glm::vec3& Position, float ParticleSize, const glm::vec4& Color) const
	{
		const FEntity Entity = Fixture.Scene.CreateEntity("Particles");
		FParticleSystemComponent& System = Fixture.Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Entity);
		System.StartColor = Color;
		System.EndColor = Color;
		System.TextureId = White;
		FParticle& Particle = System.Particles.emplace_back();
		Particle.Position = Position;
		Particle.Size = ParticleSize;
		Particle.Age = 1.0f;
		Particle.Lifetime = 2.0f;
		return Entity;
	}

	/** The pixel where a point is that is as far from the camera as the origin. */
	FPixel At(float X, float Y) const
	{
		const float PixelsPerMetre = 32.0f / (std::tan(glm::radians(30.0f)) * CameraDistance);
		return Fixture.At(static_cast<uint32>(32.0f + X * PixelsPerMetre),
						  static_cast<uint32>(32.0f - Y * PixelsPerMetre));
	}

	void Render() const
	{
		REQUIRE(Fixture.RenderAndRead());
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
};

const glm::vec4 Red(1.0f, 0.0f, 0.0f, 1.0f);
const glm::vec4 Green(0.0f, 1.0f, 0.0f, 1.0f);
} // namespace

TEST_CASE("Particles are pictures in the world that face the camera")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	SUBCASE("With anti-aliasing") {}
	SUBCASE("Without anti-aliasing")
	{
		Fixture.Renderer->SetAntiAliasing(1);
	}
	SUBCASE("Without ambient occlusion, which needs the depth before")
	{
		Fixture.Renderer->SetAmbientOcclusionSettings(FAmbientOcclusionSettings{false});
	}
	SUBCASE("From the side")
	{
		FTransformComponent& Transform = Room.Get<FTransformComponent>(Room.Camera);
		Transform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		Transform.Position = glm::vec3(CameraDistance, 0.0f, 0.0f);
	}
	Room.AddParticle(glm::vec3(0.0f), 4.0f, glm::vec4(1.0f, 0.5f, 0.25f, 1.0f));
	Room.Render();
	CHECK(PixelNear(Room.At(0.0f, 0.0f), 255, 128, 64));
	CHECK(PixelNear(Room.At(1.7f, 1.7f), 255, 128, 64));
	CHECK(PixelNear(Room.At(-1.7f, -1.7f), 255, 128, 64));
	CHECK(PixelNear(Room.At(2.4f, 0.0f), 0, 0, 0));
	CHECK(PixelNear(Room.At(0.0f, -2.4f), 0, 0, 0));
	CHECK(Fixture.Renderer->GetStats().NumParticles == 1);
	CHECK(Fixture.Renderer->GetStats().NumParticleSystems == 1);
}

TEST_CASE("Graphics drivers have nothing to say about how particles are drawn")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	Room.AddParticle(glm::vec3(0.0f), 4.0f, Red);
	// MoltenVK's messages are no validation errors, which are counted: they are only logged.
	const FScopedLogCapture Capture;
	Room.Render();
	CHECK(Fixture.Renderer->GetStats().NumParticles == 1);
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
}

TEST_CASE("Particles hide what is behind them, or add their light to it")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	Room.Get<FCameraComponent>(Room.Camera).ClearColor = glm::vec4(0.0f, 0.4f, 0.0f, 1.0f);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 4.0f, glm::vec4(0.8f, 0.0f, 0.0f, 0.5f));
	FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
	SUBCASE("Translucent")
	{
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 102, 51, 0));
	}
	SUBCASE("Additive")
	{
		System.Blend = EParticleBlend::Additive;
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 102, 102, 0));
		// More of them are brighter.
		System.Particles.push_back(System.Particles.front());
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 204, 102, 0));
	}
	SUBCASE("Glowing")
	{
		System.Intensity = 2.0f;
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 204, 51, 0));
	}
	SUBCASE("Those that cannot be seen are not drawn")
	{
		System.StartColor.a = 0.0f;
		System.EndColor.a = 0.0f;
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 102, 0));
		CHECK(Fixture.Renderer->GetStats().NumParticles == 0);
	}
	SUBCASE("Nor are those without a place")
	{
		System.Particles.front().Position.x = std::numeric_limits<float>::quiet_NaN();
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 102, 0));
	}
}

TEST_CASE("Without a texture, particles are soft round dots")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 8.0f, glm::vec4(1.0f));
	// An id that is none is the same.
	Room.Get<FParticleSystemComponent>(Entity).TextureId = 1234;
	Room.Render();
	CHECK(Room.At(0.0f, 0.0f).R > 245);
	CHECK((Room.At(2.0f, 0.0f).R > 120 && Room.At(2.0f, 0.0f).R < 170));
	CHECK(Room.At(3.6f, 3.6f).R == 0);
}

TEST_CASE("Solid things hide particles, and particles fade where they go into them")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	SUBCASE("With anti-aliasing") {}
	SUBCASE("Without anti-aliasing")
	{
		Fixture.Renderer->SetAntiAliasing(1);
	}
	// A black wall whose front is at 0, on the left half of the image.
	Fixture.AddBox(glm::vec3(-10.0f, 0.0f, -0.5f), glm::vec3(20.0f, 20.0f, 1.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f, 0.0f, -2.0f), 4.0f, glm::vec4(1.0f));
	FParticle& Particle = Room.Get<FParticleSystemComponent>(Entity).Particles.front();
	Room.Render();
	CHECK(PixelNear(Room.At(-1.0f, 0.0f), 0, 0, 0));
	CHECK(PixelNear(Room.At(1.0f, 0.0f), 255, 255, 255));

	Particle.Position.z = 3.0f;
	Room.Render();
	CHECK(PixelNear(Room.At(-1.0f, 0.0f), 255, 255, 255));

	// The ball it stands for has a radius of 2 m, a half of which is in front of the wall.
	Particle.Position.z = 1.0f;
	Room.Render();
	CHECK(PixelNear(Room.At(-1.0f, 0.0f), 128, 128, 128));
	CHECK(PixelNear(Room.At(1.0f, 0.0f), 255, 255, 255));
}

TEST_CASE("Edges in front of particles are smooth")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	if (Fixture.Renderer->GetAntiAliasing() < 4)
	{
		MESSAGE("No anti-aliasing on this device - skipped");
		return;
	}
	// The edge of a wall that is slightly slanted, before a white particle that nearly fills the image.
	const FEntity Wall =
		Fixture.AddBox(glm::vec3(0.0f), glm::vec3(4.0f, 30.0f, 0.1f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
	Room.Get<FTransformComponent>(Wall).Rotation = glm::angleAxis(0.1f, glm::vec3(0.0f, 0.0f, 1.0f));
	Room.AddParticle(glm::vec3(0.0f, 0.0f, -10.0f), 20.0f, glm::vec4(1.0f));
	Room.Render();
	int32 NumBetween = 0;
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			const int32 Value = Fixture.At(X, Y).R;
			NumBetween += Value > 30 && Value < 225 ? 1 : 0;
		}
	}
	// Two edges go through 55 rows of it, and in most of them a pixel is covered in part.
	CHECK(NumBetween > 50);
}

TEST_CASE("What is farther away is drawn first, among particles and blended meshes")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	SUBCASE("The particles of one system")
	{
		const FEntity Entity = Room.AddParticle(glm::vec3(0.0f, 0.0f, 1.0f), 4.0f, glm::vec4(1.0f));
		FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
		// The young ones are red, and the old ones green.
		System.StartColor = Red;
		System.EndColor = Green;
		System.FadeIn = 0.0f;
		System.Particles.front().Age = 0.0f;
		FParticle Other = System.Particles.front();
		Other.Age = Other.Lifetime;
		Other.Position.z = -1.0f;
		SUBCASE("The nearer one is first in memory")
		{
			System.Particles.push_back(Other);
		}
		SUBCASE("The nearer one is last in memory")
		{
			System.Particles.insert(System.Particles.begin(), Other);
		}
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 255, 0, 0));
	}
	SUBCASE("Two systems")
	{
		Room.AddParticle(glm::vec3(0.0f, 0.0f, 1.0f), 4.0f, Red);
		Room.AddParticle(glm::vec3(0.0f, 0.0f, -1.0f), 4.0f, Green);
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 255, 0, 0));
		CHECK(Fixture.Renderer->GetStats().NumParticleSystems == 2);
	}
	SUBCASE("Particles behind, between and before panes of glass")
	{
		// Each pane lets half through and shines a little itself.
		const auto AddPane = [&](float Z, const glm::vec3& Emissive)
		{
			const FEntity Pane = Fixture.AddBox(
				glm::vec3(0.0f, 0.0f, Z), glm::vec3(20.0f, 20.0f, 0.01f), glm::vec4(0.0f, 0.0f, 0.0f, 0.5f));
			FMeshRendererComponent& Material = Room.Get<FMeshRendererComponent>(Pane);
			Material.AlphaMode = EAlphaMode::Blend;
			Material.EmissiveColor = Emissive;
		};
		AddPane(0.0f, glm::vec3(0.0f, 0.0f, 0.8f));
		AddPane(4.0f, glm::vec3(0.0f, 0.0f, 0.0f));
		const FEntity Entity = Room.AddParticle(glm::vec3(0.0f, 0.0f, -2.0f), 1.0f, Red);
		FParticle& Particle = Room.Get<FParticleSystemComponent>(Entity).Particles.front();
		const auto RenderAt = [&](float Z)
		{
			Particle.Position.z = Z;
			Room.Render();
			return Room.At(0.0f, 0.0f);
		};
		CHECK(PixelNear(RenderAt(-2.0f), 64, 0, 51));
		CHECK(PixelNear(RenderAt(2.0f), 128, 0, 0));
		CHECK(PixelNear(RenderAt(6.0f), 255, 0, 0));
	}
}

TEST_CASE("Particles show the images in their texture, turned and as streaks")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 4.0f, glm::vec4(1.0f));
	FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
	FParticle& Particle = System.Particles.front();
	SUBCASE("Images are counted along the rows from the top left")
	{
		FImageData Image = FImageData::CreateSolid(64, 64, FColor8{255, 0, 0, 255});
		for (uint32 Y = 0; Y < 64; ++Y)
		{
			for (uint32 X = 0; X < 64; ++X)
			{
				const FColor8 Row = Y < 32 ? FColor8{255, 0, 0, 255} : FColor8{0, 255, 0, 255};
				Image.SetPixel(X, Y, X < 32 ? Row : FColor8{Row.R, Row.G, 255, 255});
			}
		}
		System.TextureId = Fixture.Renderer->CreateTexture(Image);
		System.ImageColumns = 2;
		System.ImageRows = 2;
		const FPixel Expected[] = {{255, 0, 0, 255}, {255, 0, 255, 255}, {0, 255, 0, 255}, {0, 255, 255, 255}};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			CAPTURE(Index);
			Particle.Image = (static_cast<float>(Index) + 0.5f) / 4.0f;
			Room.Render();
			for (const float Side : {-1.2f, 0.0f, 1.2f})
			{
				CHECK(PixelNear(Room.At(Side, Side), Expected[Index].R, Expected[Index].G, Expected[Index].B));
			}
		}
	}
	SUBCASE("Turned counter-clockwise, with the first row at the top")
	{
		FImageData Image = FImageData::CreateSolid(64, 64, FColor8{0, 0, 0, 0});
		for (uint32 Y = 0; Y < 32; ++Y)
		{
			for (uint32 X = 0; X < 64; ++X)
			{
				Image.SetPixel(X, Y, FColor8{255, 255, 255, 255});
			}
		}
		System.TextureId = Fixture.Renderer->CreateTexture(Image);
		Room.Render();
		CHECK(Room.At(0.0f, 1.0f).R > 250);
		CHECK(Room.At(0.0f, -1.0f).R < 5);
		Particle.Rotation = glm::half_pi<float>();
		Room.Render();
		CHECK(Room.At(-1.0f, 0.0f).R > 250);
		CHECK(Room.At(1.0f, 0.0f).R < 5);
	}
	SUBCASE("A streak from where it was")
	{
		Particle.Size = 1.0f;
		Particle.Velocity = glm::vec3(8.0f, 0.0f, 0.0f);
		Particle.Rotation = 1.0f;
		System.Stretch = 0.5f;
		Room.Render();
		CHECK(Room.At(0.2f, 0.0f).R > 250);
		CHECK(Room.At(-3.8f, 0.0f).R > 250);
		CHECK(Room.At(-5.0f, 0.0f).R == 0);
		CHECK(Room.At(1.0f, 0.0f).R == 0);
		CHECK(Room.At(-2.0f, 1.0f).R == 0);
		CHECK(Room.At(-2.0f, -1.0f).R == 0);
		// One that comes straight at the camera is a square.
		Particle.Velocity = glm::vec3(0.0f, 0.0f, 0.1f);
		Room.Render();
		CHECK(Room.At(0.0f, 0.0f).R > 250);
	}
}

TEST_CASE("Particles outside the image are left out, and those at the camera fade")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 2.0f, glm::vec4(1.0f));
	FParticle& Particle = Room.Get<FParticleSystemComponent>(Entity).Particles.front();
	SUBCASE("Beside it")
	{
		Particle.Position = glm::vec3(20.0f, 0.0f, 0.0f);
		Room.Render();
		CHECK(Fixture.Renderer->GetStats().NumParticles == 0);
	}
	SUBCASE("Behind the camera")
	{
		Particle.Position = glm::vec3(0.0f, 0.0f, 20.0f);
		Room.Render();
		CHECK(Fixture.Renderer->GetStats().NumParticles == 0);
	}
	SUBCASE("The camera is in its ball")
	{
		Particle.Position = glm::vec3(0.0f, 0.0f, CameraDistance - 0.9f);
		Room.Render();
		CHECK(Room.At(0.0f, 0.0f).R == 0);
	}
	SUBCASE("The camera is close to its ball")
	{
		Particle.Position = glm::vec3(0.0f, 0.0f, CameraDistance - 1.5f);
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 128, 128, 128));
	}
	SUBCASE("The entity moves them when they are in its space")
	{
		FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
		System.bLocalSpace = true;
		System.bParticlesInLocalSpace = true;
		Room.Get<FTransformComponent>(Entity).Position = glm::vec3(3.0f, 0.0f, 0.0f);
		Room.Render();
		CHECK(Room.At(0.0f, 0.0f).R == 0);
		CHECK(Room.At(3.0f, 0.0f).R > 250);
	}
}

TEST_CASE("The scene's lights shine on particles that ask for it")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 4.0f, glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
	FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
	Room.Render();
	CHECK(PixelNear(Room.At(0.0f, 0.0f), 204, 204, 204));
	System.bLit = true;
	Room.Render();
	CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 0, 0));

	SUBCASE("Light from everywhere")
	{
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.5f, 0.0f, 0.0f));
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 102, 0, 0));
	}
	SUBCASE("An environment")
	{
		FEnvironmentComponent Environment;
		Environment.EnvironmentId =
			Fixture.Renderer->CreateEnvironment(FHdrImage::CreateSolid(16, 8, glm::vec3(0.0f, 0.5f, 0.0f)));
		Environment.bDrawBackground = false;
		Fixture.Scene.GetRegistry().AddComponent<FEnvironmentComponent>(Fixture.Scene.CreateEntity("Sky"), Environment);
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 102, 0, 6));
	}
	SUBCASE("The sun, and what is in its way")
	{
		// From behind the camera.
		const FEntity Light = Fixture.AddLight();
		Room.Render();
		const int32 FromFront = Room.At(0.0f, 0.0f).R;
		CHECK(FromFront > 150);
		// From behind the particle only a little comes through.
		Room.Get<FTransformComponent>(Light).Rotation =
			glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		Room.Render();
		CHECK(Room.At(0.0f, 0.0f).R < FromFront / 2);

		// From above, with a roof over the left half of it.
		Room.Get<FTransformComponent>(Light).Rotation =
			glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		Fixture.AddBox(glm::vec3(0.0f, -5.0f, 0.0f), glm::vec3(20.0f, 0.1f, 20.0f), glm::vec4(1.0f));
		Fixture.AddBox(glm::vec3(-5.0f, 4.0f, 0.0f), glm::vec3(10.0f, 0.1f, 10.0f), glm::vec4(1.0f));
		Room.Render();
		CHECK(Room.At(1.7f, 1.0f).R > 90);
		CHECK(Room.At(-1.7f, 1.0f).R < Room.At(1.7f, 1.0f).R / 3);
	}
	SUBCASE("A lamp, and what is in its way")
	{
		const FEntity Lamp = Fixture.Scene.CreateEntity("Lamp");
		FPointLightComponent& Light = Fixture.Scene.GetRegistry().AddComponent<FPointLightComponent>(Lamp);
		Light.Color = glm::vec3(0.0f, 0.0f, 1.0f);
		Light.Intensity = 9.0f;
		Room.Get<FTransformComponent>(Lamp).Position = glm::vec3(3.0f, 0.0f, 0.0f);
		// Something to see that shadows can fall on.
		Fixture.AddBox(glm::vec3(0.0f, 0.0f, -8.0f), glm::vec3(20.0f, 20.0f, 0.1f), glm::vec4(1.0f));
		Room.Render();
		const FPixel Near = Room.At(1.7f, 0.0f);
		const FPixel Far = Room.At(-1.7f, 0.0f);
		CHECK(Near.R == 0);
		// Its corners there are 2.2 m from the lamp and look a little away from it: 0.8 * 9 / 5 * 0.37.
		CHECK(PixelNear(Near, 0, 0, 126, 10));
		CHECK(Far.B < Near.B / 2);
		// A wall between them.
		Fixture.AddBox(glm::vec3(2.4f, 0.0f, 0.0f), glm::vec3(0.1f, 6.0f, 6.0f), glm::vec4(1.0f));
		Room.Render();
		CHECK(Room.At(1.0f, 0.0f).B == 0);
	}
}

TEST_CASE("A scene that has particles after another without them, and in images of several sizes")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	Room.Render();
	CHECK(Fixture.Renderer->GetStats().NumParticles == 0);
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f), 4.0f, Red);
	const nvrhi::TextureHandle Wide = Fixture.Device->CreateRenderTarget(200, 100, nvrhi::Format::RGBA8_UNORM, "Wide");
	std::vector<uint8> Pixels;
	for (int32 Round = 0; Round < 2; ++Round)
	{
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 255, 0, 0));
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Wide));
		REQUIRE(Fixture.Device->ReadbackTexture(Wide, Pixels));
		CHECK(PixelNear(GetPixel(Pixels, 200, 100, 50), 255, 0, 0));
		Fixture.Renderer->SetAntiAliasing(Round == 0 ? 1 : 4);
	}
	Fixture.Scene.DestroyEntity(Entity);
	Room.Render();
	CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 0, 0));
}

TEST_CASE("Thousands of particles are drawn with one call for each system")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FEntity Entity = Fixture.Scene.CreateEntity("Fountain");
		FParticleSystemComponent& System = Fixture.Scene.GetRegistry().AddComponent<FParticleSystemComponent>(Entity);
		System.BurstCount = 5000;
		System.MaxParticles = 5000;
		System.FadeIn = 0.0f;
	}
	UpdateParticles(Fixture.Scene, 0.5f);
	Room.Render();
	CHECK(Fixture.Renderer->GetStats().NumParticles == 15000);
	CHECK(Fixture.Renderer->GetStats().NumParticleSystems == 3);
}

TEST_CASE("Trails are ribbons behind particles and entities")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	SUBCASE("Behind a particle, narrower and fainter away from it")
	{
		const FEntity Entity = Room.AddParticle(glm::vec3(2.0f, 0.0f, 0.0f), 2.0f, Red);
		FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
		System.Particles[0].Lifetime = 1000.0f;
		System.FadeIn = 0.0f;
		System.TrailTime = System.PointsTrailTime = 1.2f;
		for (int32 Index = 0; Index < NumParticleTrailPoints; ++Index)
		{
			System.TrailPoints.emplace_back(2.0f - 0.4f * static_cast<float>(Index), 0.0f, 0.0f);
		}
		System.Particles[0].Age = 24.0f;
		Room.Render();
		const FPixel Near = Room.At(0.5f, 0.0f);
		const FPixel Far = Room.At(-1.6f, 0.0f);
		CHECK(Near.R > 100);
		CHECK(Far.R > 10);
		CHECK(Near.R > Far.R + 40);
		CHECK(Room.At(-3.5f, 0.0f).R == 0);
		CHECK(Room.At(-1.0f, 0.9f).R == 0);
		CHECK(Fixture.Renderer->GetStats().NumParticles == 1);
		CHECK(Fixture.Renderer->GetStats().NumParticleSystems == 1);
		CHECK(Fixture.Renderer->GetStats().NumTrailPieces == 12);
	}
	SUBCASE("Behind an entity, turned to the camera or as it was")
	{
		const FEntity Entity = Fixture.Scene.CreateEntity("Sword");
		FTrailComponent& Trail = Registry.AddComponent<FTrailComponent>(Entity);
		Trail.TextureId = Room.White;
		Trail.StartColor = Trail.EndColor = Green;
		Trail.EndScale = 1.0f;
		Trail.Width = 2.0f;
		Trail.Lifetime = 10.0f;
		const auto Move = [&]
		{
			Trail.Clear();
			for (int32 Step = 0; Step <= 8; ++Step)
			{
				Registry.GetComponent<FTransformComponent>(Entity).Position.x = -4.0f + static_cast<float>(Step);
				UpdateTrails(Fixture.Scene, 0.1f);
			}
		};
		Move();
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.0f), 0, 255, 0));
		CHECK(PixelNear(Room.At(-3.5f, 0.8f), 0, 255, 0));
		CHECK(PixelNear(Room.At(3.5f, -0.8f), 0, 255, 0));
		CHECK(PixelNear(Room.At(0.0f, 1.4f), 0, 0, 0));
		CHECK(PixelNear(Room.At(4.6f, 0.0f), 0, 0, 0));
		// Its Y axis points at the camera: the blade is seen from its edge.
		Registry.GetComponent<FTransformComponent>(Entity).Rotation =
			glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		Trail.Facing = ETrailFacing::Entity;
		Move();
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.5f), 0, 0, 0));
		Registry.GetComponent<FTransformComponent>(Entity).Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		Move();
		Room.Render();
		CHECK(PixelNear(Room.At(0.0f, 0.5f), 0, 255, 0));
		CHECK(PixelNear(Room.At(0.0f, 1.4f), 0, 0, 0));
		// Something in front of it hides it.
		Fixture.AddBox(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(1.0f), glm::vec4(1.0f));
		Room.Render();
		CHECK(Room.At(0.0f, 0.0f).G < 20);
		CHECK(PixelNear(Room.At(3.0f, 0.0f), 0, 255, 0));
	}
	SUBCASE("With a texture that is repeated along it")
	{
		// Its upper half is white.
		FImageData Halves = FImageData::CreateSolid(1, 2, FColor8{255, 255, 255, 255});
		Halves.Pixels[4] = Halves.Pixels[5] = Halves.Pixels[6] = 0;
		const FEntity Entity = Fixture.Scene.CreateEntity("Track");
		FTrailComponent& Trail = Registry.AddComponent<FTrailComponent>(Entity);
		Trail.TextureId = Fixture.Renderer->CreateTexture(Halves, false);
		Trail.EndColor = Trail.StartColor;
		Trail.EndScale = 1.0f;
		Trail.Width = 2.0f;
		Trail.Lifetime = 10.0f;
		Trail.TextureLength = 4.0f;
		for (int32 Step = 0; Step <= 8; ++Step)
		{
			Registry.GetComponent<FTransformComponent>(Entity).Position.x = -4.0f + static_cast<float>(Step);
			UpdateTrails(Fixture.Scene, 0.1f);
		}
		Room.Render();
		for (const float X : {3.0f, -1.0f})
		{
			CHECK(Room.At(X, 0.0f).R > 200);
			CHECK(Room.At(X - 2.0f, 0.0f).R < 50);
		}
	}
	SUBCASE("Lit by the scene")
	{
		const FEntity Entity = Fixture.Scene.CreateEntity("Smoke");
		FTrailComponent& Trail = Registry.AddComponent<FTrailComponent>(Entity);
		Trail.TextureId = Room.White;
		Trail.EndColor = Trail.StartColor;
		Trail.EndScale = 1.0f;
		Trail.Width = 2.0f;
		Trail.Lifetime = 10.0f;
		Trail.bLit = true;
		UpdateTrails(Fixture.Scene, 0.1f);
		Registry.GetComponent<FTransformComponent>(Entity).Position.x = 2.0f;
		UpdateTrails(Fixture.Scene, 0.1f);
		Room.Render();
		CHECK(Room.At(1.0f, 0.0f).R < 5);
		Fixture.Renderer->SetAmbientColor(glm::vec3(0.5f));
		Room.Render();
		CHECK(Room.At(1.0f, 0.0f).R > 60);
	}
}

TEST_CASE("Particles can be meshes, which are lit and cast shadows")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const FParticleRoom Room(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	const FEntity Entity = Room.AddParticle(glm::vec3(0.0f, 0.0f, 2.0f), 2.0f, Red);
	FParticleSystemComponent& System = Room.Get<FParticleSystemComponent>(Entity);
	System.MeshId = Fixture.BoxMesh;
	System.TextureId = InvalidTextureId;
	Fixture.Renderer->SetAmbientColor(glm::vec3(1.0f));
	Room.Render();
	const FPixel Middle = Room.At(0.0f, 0.0f);
	CHECK(Middle.R > 100);
	CHECK(Middle.G < 60);
	CHECK(PixelNear(Room.At(2.0f, 0.0f), 0, 0, 0));
	CHECK(Fixture.Renderer->GetStats().NumParticles == 0);
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 1);
	// A click finds the system that it is of.
	FRenderView View;
	View.CameraToWorld = Fixture.Scene.GetWorldMatrix(Room.Camera);
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(64), glm::vec2(32.0f)) == Entity);
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(64), glm::vec2(5.0f)).IsNull());

	// Hundreds of them are one call.
	for (int32 Index = 0; Index < 300; ++Index)
	{
		FParticle Copy = System.Particles[0];
		Copy.Position =
			glm::vec3(static_cast<float>(Index % 20) * 0.3f - 3.0f, static_cast<float>(Index / 20) * 0.3f, 0.0f);
		Copy.Size = 0.1f;
		System.Particles.push_back(Copy);
	}
	Room.Render();
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes + Fixture.Renderer->GetStats().NumHiddenMeshes == 301);
	// The depth pass and the colour pass.
	CHECK(Fixture.Renderer->GetStats().NumDrawCalls == 2);
	System.Particles.resize(1);

	// Its shadow on a wall behind it, in the light that comes from the camera's upper right.
	Fixture.AddBox(glm::vec3(0.0f, 0.0f, -2.5f), glm::vec3(20.0f, 20.0f, 1.0f), glm::vec4(1.0f));
	const FEntity Sun = Fixture.Scene.CreateEntity("Sun");
	Registry.AddComponent<FDirectionalLightComponent>(Sun);
	Registry.GetComponent<FTransformComponent>(Sun).Rotation =
		glm::quatLookAt(glm::normalize(glm::vec3(-1.0f, 0.0f, -1.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.1f));
	Room.Render();
	// 4 m behind it and so 4 m to the left, seen from 12 m away.
	const FPixel Shadow = Room.At(-4.0f * 10.0f / 12.0f, 0.0f);
	const FPixel Bright = Room.At(4.0f * 10.0f / 12.0f, 0.0f);
	CHECK(Bright.G > Shadow.G + 60);
}
