#include <doctest/doctest.h>

#include "Platform/GlfwKeyMap.h"
#include "Platform/Input.h"

#include <GLFW/glfw3.h>

TEST_CASE("Input key press produces a one frame pressed edge and stays down")
{
	FInputState Input;
	Input.SetKey(EKey::W, true);

	CHECK(Input.IsKeyDown(EKey::W));
	CHECK(Input.WasKeyPressed(EKey::W));
	CHECK_FALSE(Input.WasKeyReleased(EKey::W));

	Input.BeginFrame();
	CHECK(Input.IsKeyDown(EKey::W));
	CHECK_FALSE(Input.WasKeyPressed(EKey::W));

	Input.SetKey(EKey::W, false);
	CHECK_FALSE(Input.IsKeyDown(EKey::W));
	CHECK(Input.WasKeyReleased(EKey::W));

	Input.BeginFrame();
	CHECK_FALSE(Input.WasKeyReleased(EKey::W));
}

TEST_CASE("Input ignores redundant state changes and invalid keys")
{
	FInputState Input;
	Input.SetKey(EKey::A, true);
	Input.BeginFrame();
	Input.SetKey(EKey::A, true); // Already down: no new edge.
	CHECK_FALSE(Input.WasKeyPressed(EKey::A));

	Input.SetKey(EKey::Unknown, true);
	Input.SetKey(EKey::Count, true);
	CHECK_FALSE(Input.IsKeyDown(EKey::Unknown));
	CHECK_FALSE(Input.IsKeyDown(EKey::Count));
}

TEST_CASE("Input mouse buttons track edges")
{
	FInputState Input;
	Input.SetMouseButton(EMouseButton::Left, true);
	CHECK(Input.IsMouseButtonDown(EMouseButton::Left));
	CHECK(Input.WasMouseButtonPressed(EMouseButton::Left));
	CHECK_FALSE(Input.IsMouseButtonDown(EMouseButton::Right));

	Input.BeginFrame();
	Input.SetMouseButton(EMouseButton::Left, false);
	CHECK(Input.WasMouseButtonReleased(EMouseButton::Left));

	Input.SetMouseButton(EMouseButton::Count, true);
	CHECK_FALSE(Input.IsMouseButtonDown(EMouseButton::Count));
}

TEST_CASE("Input cursor delta ignores the first sample and accumulates per frame")
{
	FInputState Input;
	Input.SetCursorPosition(glm::dvec2(100.0, 100.0));
	CHECK(Input.GetCursorDelta() == glm::dvec2(0.0));

	Input.SetCursorPosition(glm::dvec2(110.0, 95.0));
	Input.SetCursorPosition(glm::dvec2(115.0, 95.0));
	CHECK(Input.GetCursorDelta() == glm::dvec2(15.0, -5.0));
	CHECK(Input.GetCursorPosition() == glm::dvec2(115.0, 95.0));

	Input.BeginFrame();
	CHECK(Input.GetCursorDelta() == glm::dvec2(0.0));
	CHECK(Input.GetCursorPosition() == glm::dvec2(115.0, 95.0));
}

TEST_CASE("Input scroll accumulates and resets")
{
	FInputState Input;
	Input.AddScroll(glm::dvec2(0.0, 1.0));
	Input.AddScroll(glm::dvec2(0.0, 2.0));
	CHECK(Input.GetScroll() == glm::dvec2(0.0, 3.0));
	Input.BeginFrame();
	CHECK(Input.GetScroll() == glm::dvec2(0.0));
}

TEST_CASE("Input ReleaseAll generates release edges for held buttons")
{
	FInputState Input;
	Input.SetKey(EKey::Space, true);
	Input.SetMouseButton(EMouseButton::Right, true);
	Input.BeginFrame();

	Input.ReleaseAll();
	CHECK_FALSE(Input.IsKeyDown(EKey::Space));
	CHECK(Input.WasKeyReleased(EKey::Space));
	CHECK_FALSE(Input.IsMouseButtonDown(EMouseButton::Right));
	CHECK(Input.WasMouseButtonReleased(EMouseButton::Right));
}

TEST_CASE("GLFW key codes map to engine keys")
{
	CHECK(MapGlfwKey(GLFW_KEY_A) == EKey::A);
	CHECK(MapGlfwKey(GLFW_KEY_Z) == EKey::Z);
	CHECK(MapGlfwKey(GLFW_KEY_0) == EKey::Num0);
	CHECK(MapGlfwKey(GLFW_KEY_9) == EKey::Num9);
	CHECK(MapGlfwKey(GLFW_KEY_F1) == EKey::F1);
	CHECK(MapGlfwKey(GLFW_KEY_F12) == EKey::F12);
	CHECK(MapGlfwKey(GLFW_KEY_SPACE) == EKey::Space);
	CHECK(MapGlfwKey(GLFW_KEY_ESCAPE) == EKey::Escape);
	CHECK(MapGlfwKey(GLFW_KEY_LEFT_SHIFT) == EKey::LeftShift);
	CHECK(MapGlfwKey(GLFW_KEY_RIGHT_ALT) == EKey::RightAlt);
	CHECK(MapGlfwKey(GLFW_KEY_DOWN) == EKey::Down);
	CHECK(MapGlfwKey(GLFW_KEY_UNKNOWN) == EKey::Unknown);
	CHECK(MapGlfwKey(GLFW_KEY_KP_ENTER) == EKey::Unknown);

	CHECK(MapGlfwMouseButton(GLFW_MOUSE_BUTTON_LEFT) == EMouseButton::Left);
	CHECK(MapGlfwMouseButton(GLFW_MOUSE_BUTTON_MIDDLE) == EMouseButton::Middle);
	CHECK(MapGlfwMouseButton(GLFW_MOUSE_BUTTON_5) == EMouseButton::Count);
}
