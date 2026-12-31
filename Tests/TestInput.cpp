#include <doctest/doctest.h>

#include "Platform/GlfwGamepad.h"
#include "Platform/GlfwKeyMap.h"
#include "Platform/Input.h"

#include <GLFW/glfw3.h>

#include <limits>
#include <string>
#include <vector>

namespace
{
/** A gamepad that nobody touches, as GLFW gives it: the triggers rest at -1. */
GLFWgamepadstate MakeGamepad()
{
	GLFWgamepadstate State{};
	State.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
	State.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
	return State;
}

glm::vec2 GetLeftStick(const FInputState& Input)
{
	return {Input.GetGamepadAxis(EGamepadAxis::LeftX), Input.GetGamepadAxis(EGamepadAxis::LeftY)};
}
} // namespace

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

TEST_CASE("An ignored key goes up for those who have seen it down")
{
	FInputState Input;
	Input.SetKey(EKey::Space, true);
	Input.SetGamepadButton(EGamepadButton::FaceBottom, true);
	Input.BeginFrame();
	Input.IgnoreKey(EKey::Space, true);
	Input.IgnoreGamepadButton(EGamepadButton::FaceBottom, true);
	CHECK_FALSE(Input.IsKeyDown(EKey::Space));
	CHECK(Input.WasKeyReleased(EKey::Space));
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::FaceBottom));
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::FaceBottom));
	Input.IgnoreKey(EKey::Space);
	Input.IgnoreGamepadButton(EGamepadButton::FaceBottom);
	CHECK_FALSE(Input.WasKeyReleased(EKey::Space));
	CHECK_FALSE(Input.WasGamepadButtonReleased(EGamepadButton::FaceBottom));
	Input.IgnoreKey(EKey::Count, true);
	Input.IgnoreGamepadButton(EGamepadButton::Count, true);
}

TEST_CASE("A gamepad's buttons have edges, and its sticks and triggers values")
{
	FInputState Input;
	CHECK_FALSE(Input.IsGamepadConnected());
	Input.SetGamepadConnected(true);
	CHECK(Input.IsGamepadConnected());
	Input.SetGamepadButton(EGamepadButton::FaceLeft, true);
	Input.SetGamepadAxis(EGamepadAxis::LeftX, -0.5f);
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::FaceLeft));
	CHECK(Input.WasGamepadButtonPressed(EGamepadButton::FaceLeft));
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::FaceRight));
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftX) == -0.5f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftY) == 0.0f);

	// What is held stays so, and only the edges go.
	Input.BeginFrame();
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::FaceLeft));
	CHECK_FALSE(Input.WasGamepadButtonPressed(EGamepadButton::FaceLeft));
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftX) == -0.5f);
	Input.SetGamepadButton(EGamepadButton::FaceLeft, false);
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::FaceLeft));

	// Values stay in their range.
	Input.SetGamepadAxis(EGamepadAxis::RightY, 3.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightY) == 1.0f);
	Input.SetGamepadAxis(EGamepadAxis::RightY, -3.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightY) == -1.0f);
	Input.SetGamepadAxis(EGamepadAxis::RightY, std::numeric_limits<float>::quiet_NaN());
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightY) == 0.0f);
	Input.SetGamepadAxis(EGamepadAxis::LeftTrigger, -1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 0.0f);
	Input.SetGamepadAxis(EGamepadAxis::Count, 1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::Count) == 0.0f);
	Input.SetGamepadButton(EGamepadButton::Count, true);
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::Count));
	CHECK_FALSE(Input.WasGamepadButtonPressed(EGamepadButton::Count));
	CHECK_FALSE(Input.WasGamepadButtonReleased(EGamepadButton::Count));
}

TEST_CASE("Triggers are buttons that do not flicker where they go down")
{
	FInputState Input;
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.25f);
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::RightTrigger));
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.35f);
	CHECK(Input.WasGamepadButtonPressed(EGamepadButton::RightTrigger));
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::LeftTrigger));
	Input.BeginFrame();
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.25f);
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::RightTrigger));
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.1f);
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::RightTrigger));

	// As a button, a trigger goes all the way.
	Input.SetGamepadButton(EGamepadButton::LeftTrigger, true);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 1.0f);
	CHECK(Input.WasGamepadButtonPressed(EGamepadButton::LeftTrigger));
	Input.SetGamepadButton(EGamepadButton::LeftTrigger, false);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 0.0f);
	CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::LeftTrigger));
}

TEST_CASE("A gamepad that goes, and input that is taken away, let go of everything")
{
	const auto Hold = [](FInputState& Input)
	{
		Input.SetGamepadButton(EGamepadButton::DPadUp, true);
		Input.SetGamepadAxis(EGamepadAxis::LeftY, 1.0f);
		Input.SetGamepadAxis(EGamepadAxis::LeftTrigger, 1.0f);
		Input.BeginFrame();
	};
	const auto CheckReleased = [](const FInputState& Input)
	{
		CHECK_FALSE(Input.IsGamepadButtonDown(EGamepadButton::DPadUp));
		CHECK(Input.WasGamepadButtonReleased(EGamepadButton::DPadUp));
		CHECK(Input.WasGamepadButtonReleased(EGamepadButton::LeftTrigger));
		CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftY) == 0.0f);
		CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 0.0f);
	};
	FInputState Unplugged;
	Hold(Unplugged);
	CHECK(Unplugged.IsGamepadConnected());
	Unplugged.SetGamepadConnected(false);
	CheckReleased(Unplugged);
	CHECK_FALSE(Unplugged.IsGamepadConnected());
	CHECK_FALSE(Unplugged.IsUsingGamepad());

	FInputState Window;
	Hold(Window);
	FInputState Game;
	Game.Follow(Window, true);
	CHECK(Game.GetGamepadAxis(EGamepadAxis::LeftY) == 1.0f);
	Game.Follow(Window, false);
	CheckReleased(Game);
	CHECK(Game.IsGamepadConnected());
	Window.ReleaseAll();
	CheckReleased(Window);
}

TEST_CASE("Input knows whether the player has the gamepad or the mouse in hand")
{
	FInputState Input;
	Input.SetCursorPosition(glm::dvec2(100.0, 100.0));
	CHECK_FALSE(Input.IsUsingGamepad());
	Input.SetGamepadConnected(true);
	CHECK_FALSE(Input.IsUsingGamepad());
	Input.SetGamepadButton(EGamepadButton::FaceTop, true);
	CHECK(Input.IsUsingGamepad());
	Input.SetGamepadButton(EGamepadButton::FaceTop, false);
	CHECK(Input.IsUsingGamepad());

	// A nudge is nothing, but slow movement is one in the end, however many frames it takes.
	Input.SetCursorPosition(glm::dvec2(101.0, 101.0));
	CHECK(Input.IsUsingGamepad());
	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		Input.BeginFrame();
		Input.SetCursorPosition(Input.GetCursorPosition() + glm::dvec2(1.0, 0.0));
	}
	CHECK_FALSE(Input.IsUsingGamepad());

	Input.SetGamepadAxis(EGamepadAxis::LeftX, 0.1f);
	CHECK_FALSE(Input.IsUsingGamepad());
	Input.SetGamepadAxis(EGamepadAxis::LeftX, -0.6f);
	CHECK(Input.IsUsingGamepad());
	Input.SetGamepadAxis(EGamepadAxis::LeftX, 0.0f);
	Input.SetKey(EKey::W, true);
	CHECK_FALSE(Input.IsUsingGamepad());
	Input.SetGamepadButton(EGamepadButton::FaceTop, true);
	Input.SetKey(EKey::W, false);
	CHECK(Input.IsUsingGamepad());
	Input.AddScroll(glm::dvec2(0.0, 1.0));
	CHECK_FALSE(Input.IsUsingGamepad());

	// A cursor that comes back somewhere else was not moved there.
	Input.SetGamepadAxis(EGamepadAxis::LeftX, 1.0f);
	Input.ForgetCursorPosition();
	Input.SetCursorPosition(glm::dvec2(900.0, 500.0));
	CHECK(Input.IsUsingGamepad());
	Input.SetMouseButton(EMouseButton::Left, true);
	CHECK_FALSE(Input.IsUsingGamepad());
}

TEST_CASE("GLFW's gamepads become the engine's: buttons by their place, with the sticks' up positive")
{
	FInputState Input;
	ApplyGlfwGamepads({}, Input);
	CHECK_FALSE(Input.IsGamepadConnected());

	std::vector<GLFWgamepadstate> Gamepads{MakeGamepad()};
	ApplyGlfwGamepads(Gamepads, Input);
	CHECK(Input.IsGamepadConnected());
	CHECK_FALSE(Input.IsUsingGamepad());
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 0.0f);

	struct FExpected
	{
		int32 Code;
		EGamepadButton Button;
	};
	const FExpected Buttons[] = {{GLFW_GAMEPAD_BUTTON_CROSS, EGamepadButton::FaceBottom},
								 {GLFW_GAMEPAD_BUTTON_CIRCLE, EGamepadButton::FaceRight},
								 {GLFW_GAMEPAD_BUTTON_SQUARE, EGamepadButton::FaceLeft},
								 {GLFW_GAMEPAD_BUTTON_TRIANGLE, EGamepadButton::FaceTop},
								 {GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, EGamepadButton::LeftShoulder},
								 {GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, EGamepadButton::RightShoulder},
								 {GLFW_GAMEPAD_BUTTON_BACK, EGamepadButton::SpecialLeft},
								 {GLFW_GAMEPAD_BUTTON_START, EGamepadButton::SpecialRight},
								 {GLFW_GAMEPAD_BUTTON_LEFT_THUMB, EGamepadButton::LeftThumbstick},
								 {GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, EGamepadButton::RightThumbstick},
								 {GLFW_GAMEPAD_BUTTON_DPAD_UP, EGamepadButton::DPadUp},
								 {GLFW_GAMEPAD_BUTTON_DPAD_DOWN, EGamepadButton::DPadDown},
								 {GLFW_GAMEPAD_BUTTON_DPAD_LEFT, EGamepadButton::DPadLeft},
								 {GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, EGamepadButton::DPadRight}};
	for (const FExpected& Expected : Buttons)
	{
		CAPTURE(LexToString(Expected.Button));
		Gamepads[0] = MakeGamepad();
		Gamepads[0].buttons[Expected.Code] = GLFW_PRESS;
		ApplyGlfwGamepads(Gamepads, Input);
		for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadButton::Count); ++Index)
		{
			const EGamepadButton Button = static_cast<EGamepadButton>(Index);
			CHECK(Input.IsGamepadButtonDown(Button) == (Button == Expected.Button));
		}
	}

	Gamepads[0] = MakeGamepad();
	Gamepads[0].axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 1.0f;
	Gamepads[0].axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = -1.0f;
	Gamepads[0].axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = 1.0f;
	Gamepads[0].axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0.05f;
	ApplyGlfwGamepads(Gamepads, Input);
	CHECK(GetLeftStick(Input) == glm::vec2(1.0f, 0.0f));
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightX) == 0.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightY) == 1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::LeftTrigger) == 1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightTrigger) == doctest::Approx(0.5).epsilon(0.05));
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::LeftTrigger));

	// Pulled out, it lets go.
	Input.BeginFrame();
	ApplyGlfwGamepads({}, Input);
	CHECK(Input.WasGamepadButtonReleased(EGamepadButton::LeftTrigger));
	CHECK(GetLeftStick(Input) == glm::vec2(0.0f));
}

TEST_CASE("Sticks rest where they are not quite back in the middle, and get from there to the edge evenly")
{
	FInputState Input;
	const auto Push = [&Input](const glm::vec2& Stick)
	{
		GLFWgamepadstate Gamepad = MakeGamepad();
		Gamepad.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = Stick.x;
		Gamepad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = -Stick.y;
		ApplyGlfwGamepads({&Gamepad, 1}, Input);
		return GetLeftStick(Input);
	};
	CHECK(Push({0.15f, -0.15f}) == glm::vec2(0.0f));
	CHECK(Push({std::numeric_limits<float>::quiet_NaN(), 0.5f}) == glm::vec2(0.0f));
	// The direction stays, also near an axis, and nothing jumps where it begins to count.
	CHECK(glm::length(Push({0.25f, 0.0f})) < 0.03f);
	const glm::vec2 Slanted = Push({0.8f, 0.1f});
	CHECK(Slanted.y / Slanted.x == doctest::Approx(0.125f));
	float Previous = 0.0f;
	for (float Value = 0.25f; Value <= 1.0f; Value += 0.05f)
	{
		const float Pushed = Push({0.0f, Value}).y;
		CHECK(Pushed >= Previous);
		Previous = Pushed;
	}
	CHECK(Previous == doctest::Approx(1.0f));
	// Sticks that reach into the corners are no faster there.
	CHECK(glm::length(Push({1.0f, 1.0f})) == doctest::Approx(1.0f));
}

TEST_CASE("Several gamepads play as one")
{
	std::vector<GLFWgamepadstate> Gamepads{MakeGamepad(), MakeGamepad()};
	Gamepads[0].buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
	Gamepads[0].axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 0.4f;
	Gamepads[1].buttons[GLFW_GAMEPAD_BUTTON_B] = GLFW_PRESS;
	Gamepads[1].axes[GLFW_GAMEPAD_AXIS_LEFT_X] = -1.0f;
	Gamepads[1].axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 1.0f;
	FInputState Input;
	ApplyGlfwGamepads(Gamepads, Input);
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::FaceBottom));
	CHECK(Input.IsGamepadButtonDown(EGamepadButton::FaceRight));
	CHECK(GetLeftStick(Input).x == -1.0f);
	CHECK(Input.GetGamepadAxis(EGamepadAxis::RightTrigger) == 1.0f);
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

	for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadButton::Count); ++Index)
	{
		const EGamepadButton Gamepad = static_cast<EGamepadButton>(Index);
		EGamepadButton Parsed = EGamepadButton::Count;
		REQUIRE(LexFromString(LexToString(Gamepad), Parsed));
		CHECK(Parsed == Gamepad);
	}
	EGamepadButton Gamepad = EGamepadButton::FaceBottom;
	CHECK_FALSE(LexFromString("A", Gamepad));
	CHECK(std::string(LexToString(EGamepadButton::DPadRight)) == "DPadRight");
	CHECK(std::string(LexToString(EGamepadButton::Count)) == "Unknown");

	for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadAxis::Count); ++Index)
	{
		const EGamepadAxis Axis = static_cast<EGamepadAxis>(Index);
		EGamepadAxis Parsed = EGamepadAxis::Count;
		REQUIRE(LexFromString(LexToString(Axis), Parsed));
		CHECK(Parsed == Axis);
	}
	EGamepadAxis Axis = EGamepadAxis::LeftX;
	CHECK_FALSE(LexFromString("X", Axis));
	CHECK(std::string(LexToString(EGamepadAxis::Count)) == "Unknown");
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
