#include "Platform/GlfwKeyMap.h"

#include <GLFW/glfw3.h>

EKey MapGlfwKey(int32 GlfwKey)
{
	if (GlfwKey >= GLFW_KEY_A && GlfwKey <= GLFW_KEY_Z)
	{
		return static_cast<EKey>(static_cast<int32>(EKey::A) + (GlfwKey - GLFW_KEY_A));
	}
	if (GlfwKey >= GLFW_KEY_0 && GlfwKey <= GLFW_KEY_9)
	{
		return static_cast<EKey>(static_cast<int32>(EKey::Num0) + (GlfwKey - GLFW_KEY_0));
	}
	if (GlfwKey >= GLFW_KEY_F1 && GlfwKey <= GLFW_KEY_F12)
	{
		return static_cast<EKey>(static_cast<int32>(EKey::F1) + (GlfwKey - GLFW_KEY_F1));
	}

	switch (GlfwKey)
	{
		case GLFW_KEY_SPACE:
			return EKey::Space;
		case GLFW_KEY_ESCAPE:
			return EKey::Escape;
		case GLFW_KEY_ENTER:
			return EKey::Enter;
		case GLFW_KEY_TAB:
			return EKey::Tab;
		case GLFW_KEY_BACKSPACE:
			return EKey::Backspace;
		case GLFW_KEY_DELETE:
			return EKey::Delete;
		case GLFW_KEY_LEFT:
			return EKey::Left;
		case GLFW_KEY_RIGHT:
			return EKey::Right;
		case GLFW_KEY_UP:
			return EKey::Up;
		case GLFW_KEY_DOWN:
			return EKey::Down;
		case GLFW_KEY_LEFT_SHIFT:
			return EKey::LeftShift;
		case GLFW_KEY_RIGHT_SHIFT:
			return EKey::RightShift;
		case GLFW_KEY_LEFT_CONTROL:
			return EKey::LeftControl;
		case GLFW_KEY_RIGHT_CONTROL:
			return EKey::RightControl;
		case GLFW_KEY_LEFT_ALT:
			return EKey::LeftAlt;
		case GLFW_KEY_RIGHT_ALT:
			return EKey::RightAlt;
		default:
			return EKey::Unknown;
	}
}

EMouseButton MapGlfwMouseButton(int32 GlfwButton)
{
	switch (GlfwButton)
	{
		case GLFW_MOUSE_BUTTON_LEFT:
			return EMouseButton::Left;
		case GLFW_MOUSE_BUTTON_RIGHT:
			return EMouseButton::Right;
		case GLFW_MOUSE_BUTTON_MIDDLE:
			return EMouseButton::Middle;
		default:
			return EMouseButton::Count;
	}
}
