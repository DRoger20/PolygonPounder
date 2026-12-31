#pragma once

#include "Platform/Input.h"

#include <span>
#include <vector>

struct GLFWgamepadstate;

/**
 * Whether GLFW, which has to be initialised, can read gamepads. It looks for them when it is first asked about one, and
 * if the system refuses, it tries again at every question and logs an error each time. So ask this once, and nothing
 * more if it cannot.
 */
bool CanReadGlfwGamepads();

/** What is held on the gamepads that are connected. Joysticks that GLFW does not know the buttons of are left out. */
std::vector<GLFWgamepadstate> ReadGlfwGamepads();

/**
 * Sets Input's gamepad to what GLFW says of those that are connected, which play as one: what is held on any of them is
 * held, and each stick and trigger is that of the gamepad where it is moved the most. Sticks and triggers near their
 * rest read as untouched, since real ones never come quite back to it, and get from there to 1 evenly.
 */
void ApplyGlfwGamepads(std::span<const GLFWgamepadstate> Gamepads, FInputState& Input);
