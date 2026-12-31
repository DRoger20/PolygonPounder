#include "Graphics/ShadowCascades.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// The maths of the shadow maps alone, without a graphics device. TestLargeScenes.cpp looks at the shadows.

namespace
{
constexpr uint32 MapSize = 1024;
constexpr float Aspect = 16.0f / 9.0f;
constexpr float Distance = 200.0f;

FCameraView LookFrom(const glm::vec3& Position, float YawDegrees = 0.0f)
{
	FCameraView View;
	View.CameraToWorld =
		glm::rotate(glm::translate(glm::mat4(1.0f), Position), glm::radians(YawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
	return View;
}

FShadowMesh MakeMesh(const glm::vec3& Center, const glm::vec3& HalfExtent)
{
	return FShadowMesh{FBounds{-HalfExtent, HalfExtent}, glm::translate(glm::mat4(1.0f), Center)};
}

/** Ground of 4 km. */
FShadowMesh MakeGround()
{
	return MakeMesh(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(2000.0f, 0.5f, 2000.0f));
}

const glm::vec3 Slanted = glm::normalize(glm::vec3(0.3f, -1.0f, -0.5f));

FShadowCascades Fit(const FCameraView& View, const std::vector<FShadowMesh>& Meshes, float ShadowDistance = Distance)
{
	return FitShadowCascades(View, Aspect, Slanted, ShadowDistance, MapSize, Meshes);
}

/** Where a point is in a cascade's map: x and y from -1 to 1, the depth from 0 to 1. */
glm::vec3 Project(const FShadowCascades& Shadows, const FShadowCascade& Cascade, const glm::vec3& Point)
{
	return glm::vec3(Shadows.GetViewProjection(Cascade) * glm::vec4(Point, 1.0f));
}

bool IsInside(const glm::vec3& Projected)
{
	return std::abs(Projected.x) <= 1.0f && std::abs(Projected.y) <= 1.0f && Projected.z >= 0.0f && Projected.z <= 1.0f;
}
} // namespace

TEST_CASE("Everything the camera sees up to the shadow distance is in a map, the nearer the finer")
{
	for (const float Yaw : {0.0f, 77.0f, 200.0f})
	{
		CAPTURE(Yaw);
		const FCameraView View = LookFrom(glm::vec3(30.0f, 5.0f, -80.0f), Yaw);
		const FShadowCascades Shadows = Fit(View, {MakeGround()});
		REQUIRE(Shadows.Cascades.size() == MaxShadowCascades);
		CHECK_FALSE(Shadows.bCoversAll);
		CHECK(Shadows.Distance == Distance);
		for (size_t Index = 1; Index < Shadows.Cascades.size(); ++Index)
		{
			CHECK(Shadows.Cascades[Index].Width > 2.0f * Shadows.Cascades[Index - 1].Width);
		}
		// Shadows right in front of the camera have pixels of about a centimetre.
		CHECK(Shadows.Cascades[0].Width / MapSize < 0.015f);

		// The corners of the image at the ends of the pieces, which are 5, 20, 65 and 200 m away.
		const float Tan = std::tan(glm::radians(View.Camera.FovYDegrees) * 0.5f);
		const float Ends[] = {View.Camera.NearPlane, 5.0f, 20.0f, 65.0f, 200.0f};
		for (size_t Index = 0; Index < Shadows.Cascades.size(); ++Index)
		{
			CAPTURE(Index);
			for (const float Depth : {Ends[Index], Ends[Index + 1]})
			{
				for (const glm::vec2 Corner : {glm::vec2(1, 1), glm::vec2(1, -1), glm::vec2(-1, 1), glm::vec2(-1, -1)})
				{
					const glm::vec4 InView(Corner.x * Tan * Aspect * Depth, Corner.y * Tan * Depth, -Depth, 1.0f);
					const glm::vec3 World(View.CameraToWorld * InView);
					const glm::vec3 Projected = Project(Shadows, Shadows.Cascades[Index], World);
					CHECK(std::abs(Projected.x) <= 1.0f);
					CHECK(std::abs(Projected.y) <= 1.0f);
					CHECK(Projected.z <= 1.0f);
				}
			}
		}
	}
}

TEST_CASE("The maps keep their size and move by whole pixels while the camera moves and turns")
{
	const std::vector<FShadowMesh> Meshes = {MakeGround()};
	const FShadowCascades Before = Fit(LookFrom(glm::vec3(0.0f, 5.0f, 0.0f)), Meshes);
	const FShadowCascades After = Fit(LookFrom(glm::vec3(1.234f, 5.678f, -0.321f), 12.3f), Meshes);
	REQUIRE(Before.Cascades.size() == After.Cascades.size());
	CHECK(Before.WorldToLight == After.WorldToLight);
	for (size_t Index = 0; Index < Before.Cascades.size(); ++Index)
	{
		CAPTURE(Index);
		CHECK(Before.Cascades[Index].Width == After.Cascades[Index].Width);
		const float PixelSize = Before.Cascades[Index].Width / static_cast<float>(MapSize);
		const glm::vec2 Moved = (After.Cascades[Index].Center - Before.Cascades[Index].Center) / PixelSize;
		CHECK(glm::length(Moved) > 0.5f);
		CHECK(std::abs(Moved.x - std::round(Moved.x)) < 0.02f);
		CHECK(std::abs(Moved.y - std::round(Moved.y)) < 0.02f);
	}
}

TEST_CASE("A small scene has one map around all of it, seen from anywhere")
{
	std::vector<FShadowMesh> Meshes = {MakeMesh(glm::vec3(0.0f), glm::vec3(2.0f, 0.1f, 2.0f)),
									   MakeMesh(glm::vec3(1.0f, 3.0f, 0.0f), glm::vec3(0.5f))};
	for (const float Z : {8.0f, 40.0f, 500.0f})
	{
		CAPTURE(Z);
		const FShadowCascades Shadows = Fit(LookFrom(glm::vec3(0.0f, 1.0f, Z)), Meshes);
		REQUIRE(Shadows.Cascades.size() == 1);
		CHECK(Shadows.bCoversAll);
		const FShadowCascade& Cascade = Shadows.Cascades[0];
		CHECK(Cascade.Width < 10.0f);
		CHECK(Cascade.Casters == std::vector<uint32>{0, 1});
		for (const FShadowMesh& Mesh : Meshes)
		{
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const glm::vec3 Sign((Corner & 1) != 0 ? 1.0f : -1.0f,
									 (Corner & 2) != 0 ? 1.0f : -1.0f,
									 (Corner & 4) != 0 ? 1.0f : -1.0f);
				const glm::vec3 World(Mesh.World * glm::vec4(Mesh.Bounds.Max * Sign, 1.0f));
				CHECK(IsInside(Project(Shadows, Cascade, World)));
			}
		}
	}
}

TEST_CASE("Pieces of the way with nothing in them have no map")
{
	// From 40 m above, looking down: the ground is in the third piece, from 20 to 65 m.
	FCameraView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 40.0f, 0.0f)) *
						 glm::mat4_cast(glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)));
	std::vector<FShadowMesh> Meshes = {MakeGround()};
	const FShadowCascades Shadows = Fit(View, Meshes);
	REQUIRE(Shadows.Cascades.size() == 1);
	CHECK_FALSE(Shadows.bCoversAll);
	CHECK(IsInside(Project(Shadows, Shadows.Cascades[0], glm::vec3(0.0f))));
	CHECK(Shadows.Cascades[0].Width == Fit(LookFrom(glm::vec3(0.0f, 5.0f, 0.0f)), Meshes).Cascades[2].Width);

	// Nothing shows a shadow, or nothing casts one.
	Meshes[0].bShowsShadow = false;
	CHECK(Fit(View, Meshes).Cascades.empty());
	Meshes[0].bShowsShadow = true;
	Meshes[0].bCastsShadow = false;
	CHECK(Fit(View, Meshes).Cascades.empty());
	CHECK(Fit(View, {}).Cascades.empty());
}

TEST_CASE("Each map has the casters that are over its square, from however far away, and no others")
{
	const glm::vec3 InFront(0.0f, 0.5f, -3.0f);
	std::vector<FShadowMesh> Meshes = {
		MakeGround(),
		MakeMesh(InFront, glm::vec3(0.5f)),
		// Over it, 800 m towards the light, and beside that one.
		MakeMesh(InFront - Slanted * 800.0f, glm::vec3(1.0f)),
		MakeMesh(InFront - Slanted * 800.0f + glm::vec3(60.0f, 0.0f, 0.0f), glm::vec3(1.0f)),
		// Below the ground, on the way the light goes on from there.
		MakeMesh(InFront + Slanted * 800.0f, glm::vec3(1.0f)),
		// Far behind the camera.
		MakeMesh(glm::vec3(0.0f, 0.5f, 900.0f), glm::vec3(0.5f))};
	Meshes[0].bCastsShadow = false;
	const FShadowCascades Shadows = Fit(LookFrom(glm::vec3(0.0f, 1.7f, 0.0f)), Meshes);
	REQUIRE(Shadows.Cascades.size() == MaxShadowCascades);
	CHECK(Shadows.Cascades[0].Casters == std::vector<uint32>{1, 2});
	CHECK(Shadows.Cascades[3].Casters == std::vector<uint32>{1, 2, 3});
	const glm::vec3 High = Project(Shadows, Shadows.Cascades[0], InFront - Slanted * 800.0f);
	const glm::vec3 Low = Project(Shadows, Shadows.Cascades[0], InFront);
	CHECK(IsInside(High));
	CHECK(IsInside(Low));
	CHECK(High.z < Low.z);
}

TEST_CASE("Ground that reaches far towards the light does not stretch the depth of a map")
{
	// 4 km of ground, turned and sloping: its box in light space begins kilometres before the camera.
	FShadowMesh Ground = MakeGround();
	Ground.World = glm::rotate(Ground.World, glm::radians(30.0f), glm::normalize(glm::vec3(0.2f, 1.0f, 0.1f)));
	const FCameraView View = LookFrom(glm::vec3(0.0f, 5.0f, 0.0f));
	const FShadowCascades Shadows = Fit(View, {Ground});
	REQUIRE(Shadows.Cascades.size() == MaxShadowCascades);
	const glm::mat4 LightToMesh = glm::inverse(Shadows.WorldToLight * Ground.World);
	for (const FShadowCascade& Cascade : Shadows.Cascades)
	{
		CAPTURE(Cascade.Width);
		CHECK(Cascade.DepthRange < 2.5f * Cascade.Width);
		// All of the ground over the square is in the map: this is where the light meets it at the corners.
		for (const glm::vec2 Corner : {glm::vec2(1, 1), glm::vec2(1, -1), glm::vec2(-1, 1), glm::vec2(-1, -1)})
		{
			const glm::vec2 Across = Cascade.Center + Corner * Cascade.Width * 0.499f;
			const glm::vec3 Origin(LightToMesh * glm::vec4(Across, 0.0f, 1.0f));
			const glm::vec3 Along(LightToMesh * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
			CHECK((Ground.Bounds.Max.y - Origin.y) / Along.y >= Cascade.NearDepth);
		}
	}
}

TEST_CASE("A long mesh that passes by a square is none of its casters")
{
	// From the right of the camera to far in front of it: its box in light space holds the nearest square, it does not.
	FShadowMesh Pole;
	Pole.Bounds = FBounds{glm::vec3(-60.0f, -0.1f, -0.1f), glm::vec3(60.0f, 0.1f, 0.1f)};
	Pole.World = glm::rotate(glm::translate(glm::mat4(1.0f), glm::vec3(25.0f, 0.0f, -25.0f)),
							 glm::radians(-45.0f),
							 glm::vec3(0.0f, 1.0f, 0.0f));
	const FShadowCascades Shadows = Fit(LookFrom(glm::vec3(0.0f, 2.0f, 0.0f)), {MakeGround(), Pole});
	REQUIRE(Shadows.Cascades.size() == MaxShadowCascades);
	CHECK(Shadows.Cascades[0].Casters == std::vector<uint32>{0});
	CHECK(Shadows.Cascades[3].Casters == std::vector<uint32>{0, 1});
}

TEST_CASE("Shadows end at the shadow distance or at the camera's far plane, and unusable numbers do no harm")
{
	const std::vector<FShadowMesh> Meshes = {MakeGround()};
	FCameraView View = LookFrom(glm::vec3(0.0f, 2.0f, 0.0f));
	CHECK(Fit(View, Meshes, 50.0f).Distance == 50.0f);
	CHECK(Fit(View, Meshes, 50.0f).Cascades.back().Width < Fit(View, Meshes).Cascades.back().Width);
	CHECK(Fit(View, Meshes, 0.0f).Cascades.empty());
	CHECK(Fit(View, Meshes, -5.0f).Cascades.empty());
	CHECK(Fit(View, Meshes, std::numeric_limits<float>::quiet_NaN()).Cascades.empty());
	CHECK(FitShadowCascades(View, Aspect, Slanted, Distance, 0, Meshes).Cascades.empty());
	CHECK(FitShadowCascades(View, Aspect, Slanted, Distance, 1, Meshes).Cascades.size() == MaxShadowCascades);
	View.Camera.FarPlane = 30.0f;
	CHECK(Fit(View, Meshes).Distance == 30.0f);

	// A mesh at no usable place is no caster and does not spoil the others' maps.
	std::vector<FShadowMesh> Broken = Meshes;
	Broken.push_back(MakeMesh(glm::vec3(std::numeric_limits<float>::quiet_NaN()), glm::vec3(1.0f)));
	Broken.push_back(MakeMesh(glm::vec3(std::numeric_limits<float>::infinity()), glm::vec3(1.0f)));
	const FShadowCascades Shadows = Fit(View, Broken);
	REQUIRE(Shadows.Cascades.size() == MaxShadowCascades);
	CHECK(Shadows.Cascades.back().Casters == std::vector<uint32>{0});
	CHECK(std::isfinite(Shadows.Cascades.back().DepthRange));

	// A light from straight above has no trouble with its up direction.
	const FShadowCascades Noon =
		FitShadowCascades(View, Aspect, glm::vec3(0.0f, -1.0f, 0.0f), Distance, MapSize, Meshes);
	REQUIRE_FALSE(Noon.Cascades.empty());
	CHECK(IsInside(Project(Noon, Noon.Cascades.back(), glm::vec3(0.0f, 0.0f, -2.0f))));
}
