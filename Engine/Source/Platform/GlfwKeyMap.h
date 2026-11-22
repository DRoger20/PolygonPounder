#pragma once

#include "Platform/Input.h"

/** Translates GLFW key / mouse button codes into engine identifiers. Unmapped codes return Unknown/Count. */
EKey MapGlfwKey(int32 GlfwKey);
EMouseButton MapGlfwMouseButton(int32 GlfwButton);
