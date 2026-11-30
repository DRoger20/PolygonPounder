#include "Editor/TransformGizmo.h"

#include "HeadlessImGui.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <vector>

namespace
{
constexpr float Width = 800.0f;
constexpr float Height = 600.0f;
const glm::vec2 Center(Width * 0.5f, Height * 0.5f);

/**
 * A gizmo over a whole 800x600 window, seen from z = 10 looking down -Z: world +X is screen right and +Y screen up.
 * At the origin's depth one pixel is WorldPerPixel metres.
 */
struct FGizmoFixture
{
	FHeadlessImGui Ui{ImVec2(Width, Height)};
	FTransformGizmo Gizmo;
	FRenderView View;
	glm::mat4 World{1.0f};
	bool bSnap = false;
	bool bChanged = false;
	const float WorldPerPixel = 2.0f * 10.0f * std::tan(glm::radians(30.0f)) / Height;

	FGizmoFixture() { View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 10.0f)); }

	void Frame()
	{
		Ui.Frame(
			[this]
			{
				Gizmo.BeginFrame();
				ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
				ImGui::SetNextWindowSize(ImVec2(Width, Height));
				ImGui::Begin("View",
							 nullptr,
							 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
								 ImGuiWindowFlags_NoSavedSettings);
				bChanged |= Gizmo.Manipulate(View, glm::vec2(0.0f), glm::vec2(Width, Height), World, bSnap);
				ImGui::End();
			});
	}

	void MoveMouse(const glm::vec2& Position)
	{
		ImGui::GetIO().AddMousePosEvent(Position.x, Position.y);
		Frame();
	}

	void SetButton(bool bDown)
	{
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, bDown);
		Frame();
	}

	/** The distances from the centre along Direction (in steps of 2 pixels) at which a handle is hovered. */
	std::vector<float> FindHovered(const glm::vec2& Direction, float From, float To)
	{
		std::vector<float> Distances;
		for (float Distance = From; Distance <= To; Distance += 2.0f)
		{
			MoveMouse(Center + Direction * Distance);
			if (Gizmo.IsHovered())
			{
				Distances.push_back(Distance);
			}
		}
		return Distances;
	}

	/** Grabs at From and drags to To in two steps. */
	void Drag(const glm::vec2& From, const glm::vec2& To)
	{
		MoveMouse(From);
		SetButton(true);
		CHECK(Gizmo.IsUsing());
		MoveMouse((From + To) * 0.5f);
		MoveMouse(To);
		SetButton(false);
		CHECK_FALSE(Gizmo.IsUsing());
	}

	/** The middle of the first run of hovered distances. */
	static float Middle(const std::vector<float>& Distances)
	{
		size_t End = 1;
		while (End < Distances.size() && Distances[End] - Distances[End - 1] <= 2.5f)
		{
			++End;
		}
		return Distances[(End - 1) / 2];
	}
};

bool Near(const glm::vec3& A, const glm::vec3& B, float Tolerance = 1e-3f)
{
	return glm::all(glm::lessThanEqual(glm::abs(A - B), glm::vec3(Tolerance)));
}
} // namespace

TEST_CASE("Dragging the gizmo's X arrow moves along X by the distance under the mouse")
{
	FGizmoFixture Fixture;
	const std::vector<float> Hovered = Fixture.FindHovered(glm::vec2(1.0f, 0.0f), 12.0f, 300.0f);
	REQUIRE_FALSE(Hovered.empty());
	const glm::vec2 Grab = Center + glm::vec2(FGizmoFixture::Middle(Hovered), 0.0f);
	CHECK_FALSE(Fixture.bChanged);

	Fixture.Drag(Grab, Grab + glm::vec2(60.0f, 0.0f));
	CHECK(Fixture.bChanged);
	const glm::vec3 Position(Fixture.World[3]);
	CHECK(Position.x == doctest::Approx(60.0f * Fixture.WorldPerPixel).epsilon(0.05));
	CHECK(std::abs(Position.y) < 1e-3f);
	CHECK(std::abs(Position.z) < 1e-3f);
	// Only the position changed.
	CHECK(Near(glm::vec3(Fixture.World[0]), glm::vec3(1.0f, 0.0f, 0.0f)));

	// Away from the handles nothing is hovered, and moving the mouse changes nothing.
	Fixture.bChanged = false;
	Fixture.MoveMouse(glm::vec2(20.0f, 20.0f));
	CHECK_FALSE(Fixture.Gizmo.IsHovered());
	CHECK_FALSE(Fixture.bChanged);
}

TEST_CASE("Snapping moves the gizmo in whole steps")
{
	FGizmoFixture Fixture;
	Fixture.bSnap = true;
	Fixture.Gizmo.TranslateSnap = 0.5f;
	const std::vector<float> Hovered = Fixture.FindHovered(glm::vec2(1.0f, 0.0f), 12.0f, 300.0f);
	REQUIRE_FALSE(Hovered.empty());
	const glm::vec2 Grab = Center + glm::vec2(FGizmoFixture::Middle(Hovered), 0.0f);
	Fixture.Drag(Grab, Grab + glm::vec2(60.0f, 0.0f));
	// 60 pixels are about 1.15 m: snapped to 1.
	CHECK(Fixture.World[3].x == doctest::Approx(1.0f));
}

TEST_CASE("Rotating with the gizmo turns around the axis of the ring that was grabbed")
{
	FGizmoFixture Fixture;
	Fixture.Gizmo.Operation = EGizmoOperation::Rotate;
	// Seen down -Z, the Z ring is a circle around the centre; the X and Y rings are edge on, along the screen axes.
	const glm::vec2 Diagonal = glm::normalize(glm::vec2(1.0f, -1.0f));
	const std::vector<float> Hovered = Fixture.FindHovered(Diagonal, 20.0f, 300.0f);
	REQUIRE_FALSE(Hovered.empty());
	const glm::vec2 Grab = Center + Diagonal * FGizmoFixture::Middle(Hovered);
	// Along the ring, a quarter of the way towards the top.
	Fixture.Drag(Grab, Grab + glm::vec2(-30.0f, -30.0f));
	CHECK(Fixture.bChanged);
	CHECK(Near(glm::vec3(Fixture.World[2]), glm::vec3(0.0f, 0.0f, 1.0f)));
	CHECK(Near(glm::vec3(Fixture.World[3]), glm::vec3(0.0f)));
	const glm::vec3 XAxis(Fixture.World[0]);
	CHECK(std::abs(XAxis.z) < 1e-3f);
	CHECK(glm::length(XAxis) == doctest::Approx(1.0f));
	CHECK(std::abs(XAxis.y) > 0.1f);
}

TEST_CASE("Scaling with the gizmo stretches one axis")
{
	FGizmoFixture Fixture;
	Fixture.Gizmo.Operation = EGizmoOperation::Scale;
	const std::vector<float> Hovered = Fixture.FindHovered(glm::vec2(1.0f, 0.0f), 12.0f, 300.0f);
	REQUIRE_FALSE(Hovered.empty());
	const glm::vec2 Grab = Center + glm::vec2(FGizmoFixture::Middle(Hovered), 0.0f);
	Fixture.Drag(Grab, Grab + glm::vec2(40.0f, 0.0f));
	CHECK(Fixture.bChanged);
	CHECK(glm::length(glm::vec3(Fixture.World[0])) > 1.05f);
	CHECK(glm::length(glm::vec3(Fixture.World[1])) == doctest::Approx(1.0f));
	CHECK(glm::length(glm::vec3(Fixture.World[2])) == doctest::Approx(1.0f));
	CHECK(Near(glm::vec3(Fixture.World[3]), glm::vec3(0.0f)));
}

TEST_CASE("In local space the handles follow the object's axes")
{
	FGizmoFixture Fixture;
	Fixture.World = glm::mat4_cast(glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 0.0f, 1.0f)));
	// In world space the X arrow is along the screen's x axis.
	CHECK_FALSE(Fixture.FindHovered(glm::vec2(1.0f, 0.0f), 30.0f, 200.0f).empty());

	// In local space it points up and right, and nothing lies along the screen's x axis.
	Fixture.Gizmo.Space = EGizmoSpace::Local;
	CHECK(Fixture.FindHovered(glm::vec2(1.0f, 0.0f), 30.0f, 200.0f).empty());
	const glm::vec2 Diagonal = glm::normalize(glm::vec2(1.0f, -1.0f));
	const std::vector<float> Hovered = Fixture.FindHovered(Diagonal, 30.0f, 300.0f);
	REQUIRE_FALSE(Hovered.empty());
	const glm::vec2 Grab = Center + Diagonal * FGizmoFixture::Middle(Hovered);
	Fixture.Drag(Grab, Grab + Diagonal * 40.0f);
	const glm::vec3 Position(Fixture.World[3]);
	CHECK(Position.x > 0.1f);
	CHECK(Position.x == doctest::Approx(Position.y).epsilon(0.02));
	CHECK(std::abs(Position.z) < 1e-3f);
}

TEST_CASE("A gizmo behind the camera or in an empty rectangle is not drawn or hovered")
{
	FGizmoFixture Fixture;
	Fixture.World = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 20.0f));
	Fixture.MoveMouse(Center);
	CHECK_FALSE(Fixture.Gizmo.IsHovered());
	Fixture.SetButton(true);
	Fixture.MoveMouse(Center + glm::vec2(50.0f, 0.0f));
	Fixture.SetButton(false);
	CHECK_FALSE(Fixture.bChanged);
	CHECK(Fixture.World[3].z == 20.0f);

	glm::mat4 World(1.0f);
	bool bChanged = true;
	Fixture.Ui.Frame(
		[&]
		{
			Fixture.Gizmo.BeginFrame();
			ImGui::Begin("Empty");
			bChanged = Fixture.Gizmo.Manipulate(Fixture.View, glm::vec2(0.0f), glm::vec2(0.0f, 100.0f), World, false);
			ImGui::End();
		});
	CHECK_FALSE(bChanged);
	CHECK_FALSE(Fixture.Gizmo.IsHovered());
}
