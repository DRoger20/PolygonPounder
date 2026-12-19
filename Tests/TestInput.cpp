#include <doctest/doctest.h>

#include "Platform/GlfwKeyMap.h"
#include "Platform/Input.h"

#include <GLFW/glfw3.h>

#include <string>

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

TEST_CASE("Input forgets where the cursor was, so a jump is no movement")
{
	FInputState Input;
	Input.SetCursorPosition(glm::dvec2(100.0, 100.0));
	Input.SetCursorPosition(glm::dvec2(104.0, 100.0));
	Input.ForgetCursorPosition();
	Input.SetCursorPosition(glm::dvec2(640.0, 360.0));
	CHECK(Input.GetCursorDelta() == glm::dvec2(4.0, 0.0));
	CHECK(Input.GetCursorPosition() == glm::dvec2(640.0, 360.0));
	Input.SetCursorPosition(glm::dvec2(642.0, 361.0));
	CHECK(Input.GetCursorDelta() == glm::dvec2(6.0, 1.0));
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

TEST_CASE("Input that follows another mirrors it while passing, and otherwise reads as untouched")
{
	FInputState Window;
	FInputState Game;
	Window.SetCursorPosition(glm::dvec2(10.0, 10.0));
	Window.SetKey(EKey::W, true);
	Window.SetMouseButton(EMouseButton::Left, true);
	Game.Follow(Window, true);
	CHECK(Game.IsKeyDown(EKey::W));
	CHECK(Game.WasKeyPressed(EKey::W));
	CHECK(Game.IsMouseButtonDown(EMouseButton::Left));

	// The game loses the input: what it held is released once, and nothing moves.
	Window.BeginFrame();
	Window.SetCursorPosition(glm::dvec2(30.0, 40.0));
	Window.AddScroll(glm::dvec2(0.0, 1.0));
	Game.Follow(Window, false);
	CHECK_FALSE(Game.IsKeyDown(EKey::W));
	CHECK(Game.WasKeyReleased(EKey::W));
	CHECK(Game.WasMouseButtonReleased(EMouseButton::Left));
	CHECK(Game.GetCursorPosition() == glm::dvec2(10.0, 10.0));
	CHECK_FALSE(Game.HasCursorPosition());
	CHECK(Game.GetCursorDelta() == glm::dvec2(0.0));
	CHECK(Game.GetScroll() == glm::dvec2(0.0));

	Window.BeginFrame();
	Window.SetKey(EKey::A, true);
	Game.Follow(Window, false);
	CHECK_FALSE(Game.WasKeyReleased(EKey::W));
	CHECK_FALSE(Game.IsKeyDown(EKey::A));

	// Passing again picks up the window's state as it is.
	Window.BeginFrame();
	Game.Follow(Window, true);
	CHECK(Game.IsKeyDown(EKey::A));
	CHECK(Game.IsKeyDown(EKey::W));
	CHECK(Game.GetCursorPosition() == glm::dvec2(30.0, 40.0));
	CHECK(Game.HasCursorPosition());
}

TEST_CASE("The cursor has a position once it has moved, on a screen that can be a part of another")
{
	FInputState Input;
	CHECK_FALSE(Input.HasCursorPosition());
	CHECK(Input.GetScreenSize() == glm::dvec2(0.0));
	Input.SetScreenSize(glm::dvec2(1920.0, 1080.0));
	Input.SetCursorPosition(glm::dvec2(500.0, 300.0));
	CHECK(Input.HasCursorPosition());
	Input.BeginFrame();
	CHECK(Input.HasCursorPosition());
	CHECK(Input.GetScreenSize() == glm::dvec2(1920.0, 1080.0));

	FInputState Part;
	Input.SetCursorPosition(glm::dvec2(510.0, 300.0));
	Part.Follow(Input, true);
	Part.CropScreen(glm::dvec2(400.0, 200.0), glm::dvec2(800.0, 600.0));
	CHECK(Part.GetCursorPosition() == glm::dvec2(110.0, 100.0));
	CHECK(Part.GetCursorDelta() == glm::dvec2(10.0, 0.0));
	CHECK(Part.GetScreenSize() == glm::dvec2(800.0, 600.0));

	Input.ForgetCursorPosition();
	CHECK_FALSE(Input.HasCursorPosition());
}

TEST_CASE("An ignored mouse button reads as untouched, and the others as they are")
{
	FInputState Input;
	Input.SetMouseButton(EMouseButton::Left, true);
	Input.SetMouseButton(EMouseButton::Right, true);
	Input.IgnoreMouseButton(EMouseButton::Left);
	CHECK_FALSE(Input.IsMouseButtonDown(EMouseButton::Left));
	CHECK_FALSE(Input.WasMouseButtonPressed(EMouseButton::Left));
	CHECK(Input.IsMouseButtonDown(EMouseButton::Right));
	CHECK(Input.WasMouseButtonPressed(EMouseButton::Right));
	Input.BeginFrame();
	Input.SetMouseButton(EMouseButton::Right, false);
	Input.IgnoreMouseButton(EMouseButton::Right);
	CHECK_FALSE(Input.WasMouseButtonReleased(EMouseButton::Right));
	Input.IgnoreMouseButton(EMouseButton::Count);
}

TEST_CASE("Keys and mouse buttons have names that read back")
{
	for (uint8 Index = 1; Index < static_cast<uint8>(EKey::Count); ++Index)
	{
		const EKey Key = static_cast<EKey>(Index);
		EKey Parsed = EKey::Unknown;
		REQUIRE(LexFromString(LexToString(Key), Parsed));
		CHECK(Parsed == Key);
	}
	CHECK(std::string(LexToString(EKey::LeftShift)) == "LeftShift");
	CHECK(std::string(LexToString(EKey::Num7)) == "Num7");
	EKey Key = EKey::A;
	CHECK_FALSE(LexFromString("Unknown", Key));
	CHECK_FALSE(LexFromString("space", Key));
	CHECK_FALSE(LexFromString("", Key));
	CHECK(Key == EKey::A);

	EMouseButton Button = EMouseButton::Left;
	CHECK(LexFromString("Middle", Button));
	CHECK(Button == EMouseButton::Middle);
	CHECK_FALSE(LexFromString("Back", Button));
	CHECK(std::string(LexToString(EMouseButton::Right)) == "Right");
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
