#include "Editor/LightVisuals.h"

#include "Core/Components.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

// What the editor shows of lights, without a graphics device. TestEditor.cpp clicks on it.

namespace
{
constexpr std::array<FTextureId, NumLightIcons> Textures = {11, 12, 13};

template <typename LightType>
FEntity AddLight(FScene& Scene, const glm::vec3& Position)
{
	const FEntity Entity = Scene.CreateEntity("Light");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position = Position;
	Scene.GetRegistry().AddComponent<LightType>(Entity);
	return Entity;
}

bool Near(const glm::vec3& A, const glm::vec3& B)
{
	return glm::distance(A, B) < 1e-3f;
}

/** The farthest that the ends of the lines are from a point. */
float GetReach(const std::vector<FWorldLine>& Lines, const glm::vec3& Point)
{
	float Reach = 0.0f;
	for (const FWorldLine& Line : Lines)
	{
		Reach = std::max({Reach, glm::distance(Line.From, Point), glm::distance(Line.To, Point)});
	}
	return Reach;
}
} // namespace

TEST_CASE("Each light has an icon where it is, in its colour, and an entity has one")
{
	FScene Scene;
	Scene.CreateEntity("Nothing");
	const FEntity Point = AddLight<FPointLightComponent>(Scene, glm::vec3(1.0f, 2.0f, 3.0f));
	const FEntity Spot = AddLight<FSpotLightComponent>(Scene, glm::vec3(4.0f, 5.0f, 6.0f));
	const FEntity Sun = AddLight<FDirectionalLightComponent>(Scene, glm::vec3(0.0f));
	FRegistry& Registry = Scene.GetRegistry();
	Registry.GetComponent<FPointLightComponent>(Point).Color = glm::vec3(0.0f, 0.0f, 0.01f);
	Registry.GetComponent<FSpotLightComponent>(Spot).Color = glm::vec3(1.0f);
	// Lights that are off can be found too.
	Registry.GetComponent<FSpotLightComponent>(Spot).Intensity = 0.0f;
	Registry.GetComponent<FDirectionalLightComponent>(Sun).Color = glm::vec3(0.0f);

	const std::vector<FViewIcon> Icons = GetLightIcons(Scene, Textures);
	REQUIRE(Icons.size() == 3);
	const auto Find = [&Icons](FEntity Entity)
	{
		const auto Icon =
			std::find_if(Icons.begin(), Icons.end(), [Entity](const FViewIcon& Each) { return Each.Entity == Entity; });
		REQUIRE(Icon != Icons.end());
		return *Icon;
	};
	CHECK(Find(Point).TextureId == 11);
	CHECK(Near(Find(Point).Position, glm::vec3(1.0f, 2.0f, 3.0f)));
	CHECK(Find(Spot).TextureId == 12);
	CHECK(Find(Spot).Color == glm::vec4(1.0f));
	CHECK(Find(Sun).TextureId == 13);
	// Blue for a blue light, however dim, but not too dark to see, and white for a black one.
	const glm::vec4 Blue = Find(Point).Color;
	CHECK(Blue.b == doctest::Approx(1.0f));
	CHECK(Blue.r < 0.7f);
	CHECK(Blue.r > 0.3f);
	CHECK(Blue.a == 1.0f);
	CHECK(Find(Sun).Color == glm::vec4(1.0f));

	// With every kind of light, the entity still has a single icon.
	Registry.AddComponent<FSpotLightComponent>(Point);
	Registry.AddComponent<FDirectionalLightComponent>(Point);
	Registry.AddComponent<FDirectionalLightComponent>(Spot);
	CHECK(GetLightIcons(Scene, Textures).size() == 3);
}

TEST_CASE("The icons are different white pictures with a dark edge, on nothing")
{
	for (const ELightIcon Icon : {ELightIcon::Point, ELightIcon::Spot, ELightIcon::Directional})
	{
		CAPTURE(static_cast<int32>(Icon));
		const FImageData Image = MakeLightIcon(Icon);
		REQUIRE(Image.IsValid());
		size_t NumWhite = 0;
		size_t NumDark = 0;
		size_t NumEmpty = 0;
		for (uint32 Y = 0; Y < Image.Height; ++Y)
		{
			for (uint32 X = 0; X < Image.Width; ++X)
			{
				const FColor8 Pixel = Image.GetPixel(X, Y);
				NumWhite += Pixel.R > 250 && Pixel.A > 250 ? 1 : 0;
				NumDark += Pixel.R < 40 && Pixel.A > 100 ? 1 : 0;
				NumEmpty += Pixel.A == 0 ? 1 : 0;
				// Nothing is cut off by the image's edge.
				if (X == 0 || Y == 0 || X + 1 == Image.Width || Y + 1 == Image.Height)
				{
					CHECK(Pixel.A == 0);
				}
			}
		}
		const size_t NumPixels = static_cast<size_t>(Image.Width) * Image.Height;
		CHECK(NumWhite > NumPixels / 10);
		CHECK(NumDark > NumPixels / 20);
		CHECK(NumEmpty > NumPixels / 4);
	}
	CHECK(MakeLightIcon(ELightIcon::Point).Pixels != MakeLightIcon(ELightIcon::Spot).Pixels);
	CHECK(MakeLightIcon(ELightIcon::Point).Pixels != MakeLightIcon(ELightIcon::Directional).Pixels);
}

TEST_CASE("A point light's shape is as large as it reaches, whatever the entity's scale")
{
	FScene Scene;
	const glm::vec3 Position(1.0f, 2.0f, 3.0f);
	const FEntity Light = AddLight<FPointLightComponent>(Scene, Position);
	Scene.GetRegistry().GetComponent<FPointLightComponent>(Light).AttenuationRadius = 4.0f;
	Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Scale = glm::vec3(3.0f, 0.1f, 1.0f);
	const std::vector<FWorldLine> Lines = GetLightShape(Scene, Light);
	REQUIRE_FALSE(Lines.empty());
	glm::vec3 Low(1000.0f);
	glm::vec3 High(-1000.0f);
	for (const FWorldLine& Line : Lines)
	{
		CHECK(glm::distance(Line.From, Position) == doctest::Approx(4.0f));
		CHECK(glm::distance(Line.To, Position) == doctest::Approx(4.0f));
		Low = glm::min(Low, Line.From);
		High = glm::max(High, Line.From);
	}
	CHECK(Near(Low, Position - 4.0f));
	CHECK(Near(High, Position + 4.0f));
}

TEST_CASE("A spot light's shape is its cones, the inner one faint, and a directional light's an arrow")
{
	FScene Scene;
	const FEntity Spot = AddLight<FSpotLightComponent>(Scene, glm::vec3(0.0f, 5.0f, 0.0f));
	FRegistry& Registry = Scene.GetRegistry();
	// Straight down.
	Registry.GetComponent<FTransformComponent>(Spot).Rotation =
		glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	FSpotLightComponent& Light = Registry.GetComponent<FSpotLightComponent>(Spot);
	Light.AttenuationRadius = 2.0f;
	Light.OuterConeAngle = 60.0f;
	Light.InnerConeAngle = 30.0f;
	std::vector<FWorldLine> Inner;
	std::vector<FWorldLine> Outer;
	for (const FWorldLine& Line : GetLightShape(Scene, Spot))
	{
		(Line.bFaint ? Inner : Outer).push_back(Line);
		CHECK(Line.From.y <= 5.001f);
		CHECK(Line.To.y <= 5.001f);
	}
	const auto GetWidth = [](const std::vector<FWorldLine>& Lines)
	{
		float Width = 0.0f;
		for (const FWorldLine& Line : Lines)
		{
			Width = std::max(Width, glm::length(glm::vec2(Line.To.x, Line.To.z)));
		}
		return Width;
	};
	CHECK(GetWidth(Outer) == doctest::Approx(2.0f * std::sin(glm::radians(60.0f))));
	CHECK(GetWidth(Inner) == doctest::Approx(1.0f));
	CHECK(GetReach(Outer, glm::vec3(0.0f, 5.0f, 0.0f)) == doctest::Approx(2.0f));

	const FEntity Sun = AddLight<FDirectionalLightComponent>(Scene, glm::vec3(1.0f));
	const std::vector<FWorldLine> Arrow = GetLightShape(Scene, Sun);
	REQUIRE(Arrow.size() == 5);
	CHECK(Near(Arrow[0].From, glm::vec3(1.0f)));
	CHECK(Near(glm::normalize(Arrow[0].To - Arrow[0].From), glm::vec3(0.0f, 0.0f, -1.0f)));
}

TEST_CASE("There is no shape for what shines on nothing")
{
	FScene Scene;
	CHECK(GetLightShape(Scene, NullEntity).empty());
	CHECK(GetLightShape(Scene, Scene.CreateEntity("Nothing")).empty());
	const FEntity Light = AddLight<FPointLightComponent>(Scene, glm::vec3(0.0f));
	CHECK_FALSE(GetLightShape(Scene, Light).empty());
	Scene.GetRegistry().GetComponent<FPointLightComponent>(Light).AttenuationRadius = 0.0f;
	CHECK(GetLightShape(Scene, Light).empty());
	Scene.DestroyEntity(Light);
	CHECK(GetLightShape(Scene, Light).empty());
}

TEST_CASE("Lines are cut off where they go behind the camera")
{
	// From Z = 10 along -Z, 90 degrees: a metre is 50 pixels / the distance on 100 of them.
	FCameraView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 10.0f));
	View.Camera.FovYDegrees = 90.0f;
	const glm::vec2 Screen(100.0f);
	const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(1.0f);
	const auto Project = [&](const glm::vec3& From, const glm::vec3& To)
	{ return ProjectLine({From, To, false}, ViewProjection, Screen); };

	const auto Whole = Project(glm::vec3(0.0f), glm::vec3(5.0f, 5.0f, 0.0f));
	REQUIRE(Whole);
	CHECK(glm::distance((*Whole)[0], glm::vec2(50.0f)) < 0.01f);
	CHECK(glm::distance((*Whole)[1], glm::vec2(75.0f, 25.0f)) < 0.01f);

	// Up and past the camera: the part in front of it goes on straight up out of the image, either way around.
	const glm::vec3 Front(0.0f, 1.0f, 0.0f);
	const glm::vec3 Back(0.0f, 1.0f, 20.0f);
	const auto Cut = Project(Front, Back);
	REQUIRE(Cut);
	CHECK(glm::distance((*Cut)[0], glm::vec2(50.0f, 45.0f)) < 0.01f);
	CHECK((*Cut)[1].x == doctest::Approx(50.0f));
	CHECK((*Cut)[1].y < 0.0f);
	const auto Reversed = Project(Back, Front);
	REQUIRE(Reversed);
	CHECK(glm::distance((*Reversed)[1], (*Cut)[0]) < 0.01f);
	CHECK((*Reversed)[0].y < 0.0f);

	CHECK_FALSE(Project(Back, Back + glm::vec3(1.0f)));
	CHECK_FALSE(Project(glm::vec3(std::numeric_limits<float>::quiet_NaN()), Front));
}
