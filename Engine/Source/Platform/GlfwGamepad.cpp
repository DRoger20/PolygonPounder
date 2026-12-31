#include "Platform/GlfwGamepad.h"

#include <GLFW/glfw3.h>

#include <algorithm>

namespace
{
struct FButtonCode
{
	int32 Code;
	EGamepadButton Button;
};

constexpr FButtonCode ButtonCodes[] = {
	{GLFW_GAMEPAD_BUTTON_A, EGamepadButton::FaceBottom},
	{GLFW_GAMEPAD_BUTTON_B, EGamepadButton::FaceRight},
	{GLFW_GAMEPAD_BUTTON_X, EGamepadButton::FaceLeft},
	{GLFW_GAMEPAD_BUTTON_Y, EGamepadButton::FaceTop},
	{GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, EGamepadButton::LeftShoulder},
	{GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, EGamepadButton::RightShoulder},
	{GLFW_GAMEPAD_BUTTON_BACK, EGamepadButton::SpecialLeft},
	{GLFW_GAMEPAD_BUTTON_START, EGamepadButton::SpecialRight},
	{GLFW_GAMEPAD_BUTTON_LEFT_THUMB, EGamepadButton::LeftThumbstick},
	{GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, EGamepadButton::RightThumbstick},
	{GLFW_GAMEPAD_BUTTON_DPAD_UP, EGamepadButton::DPadUp},
	{GLFW_GAMEPAD_BUTTON_DPAD_DOWN, EGamepadButton::DPadDown},
	{GLFW_GAMEPAD_BUTTON_DPAD_LEFT, EGamepadButton::DPadLeft},
	{GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, EGamepadButton::DPadRight},
};

/** How far sticks and triggers are from their rest, of 1, where they begin to count, and where they count fully. */
constexpr float StickDeadZone = 0.24f;
constexpr float StickFull = 0.95f;
constexpr float TriggerDeadZone = 0.05f;

/** The stick on two axes of a gamepad, up being positive. The dead zone is round, or a stick would stick to its axes.
 */
glm::vec2 ReadStick(const GLFWgamepadstate& Gamepad, int32 AxisX, int32 AxisY)
{
	const glm::vec2 Stick(Gamepad.axes[AxisX], -Gamepad.axes[AxisY]);
	const float Length = glm::length(Stick);
	// Written so that NaN is at rest too.
	if (!(Length > StickDeadZone))
	{
		return glm::vec2(0.0f);
	}
	return Stick / Length * std::min((Length - StickDeadZone) / (StickFull - StickDeadZone), 1.0f);
}

float ReadTrigger(const GLFWgamepadstate& Gamepad, int32 Axis)
{
	const float Value = Gamepad.axes[Axis];
	// From -1 to 1, and exactly 0 if the gamepad has no such trigger.
	const float Pulled = Value == 0.0f ? 0.0f : 0.5f + 0.5f * Value;
	return Pulled > TriggerDeadZone ? (Pulled - TriggerDeadZone) / (1.0f - TriggerDeadZone) : 0.0f;
}
} // namespace

bool CanReadGlfwGamepads()
{
	glfwJoystickPresent(GLFW_JOYSTICK_1);
	// Also an error of a single device, which is said once.
	glfwGetError(nullptr);
	glfwJoystickPresent(GLFW_JOYSTICK_1);
	return glfwGetError(nullptr) == GLFW_NO_ERROR;
}

std::vector<GLFWgamepadstate> ReadGlfwGamepads()
{
	std::vector<GLFWgamepadstate> Gamepads;
	for (int Joystick = GLFW_JOYSTICK_1; Joystick <= GLFW_JOYSTICK_LAST; ++Joystick)
	{
		GLFWgamepadstate State;
		if (glfwGetGamepadState(Joystick, &State) == GLFW_TRUE)
		{
			Gamepads.push_back(State);
		}
	}
	return Gamepads;
}

void ApplyGlfwGamepads(std::span<const GLFWgamepadstate> Gamepads, FInputState& Input)
{
	Input.SetGamepadConnected(!Gamepads.empty());
	if (Gamepads.empty())
	{
		return;
	}
	for (const FButtonCode& Button : ButtonCodes)
	{
		Input.SetGamepadButton(Button.Button,
							   std::any_of(Gamepads.begin(),
										   Gamepads.end(),
										   [&Button](const GLFWgamepadstate& Gamepad)
										   { return Gamepad.buttons[Button.Code] == GLFW_PRESS; }));
	}
	glm::vec2 Left(0.0f);
	glm::vec2 Right(0.0f);
	float LeftTrigger = 0.0f;
	float RightTrigger = 0.0f;
	const auto TakeFarther = [](glm::vec2& Stick, const glm::vec2& Other)
	{
		if (glm::length(Other) > glm::length(Stick))
		{
			Stick = Other;
		}
	};
	for (const GLFWgamepadstate& Gamepad : Gamepads)
	{
		TakeFarther(Left, ReadStick(Gamepad, GLFW_GAMEPAD_AXIS_LEFT_X, GLFW_GAMEPAD_AXIS_LEFT_Y));
		TakeFarther(Right, ReadStick(Gamepad, GLFW_GAMEPAD_AXIS_RIGHT_X, GLFW_GAMEPAD_AXIS_RIGHT_Y));
		LeftTrigger = std::max(LeftTrigger, ReadTrigger(Gamepad, GLFW_GAMEPAD_AXIS_LEFT_TRIGGER));
		RightTrigger = std::max(RightTrigger, ReadTrigger(Gamepad, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER));
	}
	Input.SetGamepadAxis(EGamepadAxis::LeftX, Left.x);
	Input.SetGamepadAxis(EGamepadAxis::LeftY, Left.y);
	Input.SetGamepadAxis(EGamepadAxis::RightX, Right.x);
	Input.SetGamepadAxis(EGamepadAxis::RightY, Right.y);
	Input.SetGamepadAxis(EGamepadAxis::LeftTrigger, LeftTrigger);
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, RightTrigger);
}
