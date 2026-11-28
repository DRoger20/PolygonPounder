#include "Platform/Window.h"

#include "Core/Log.h"
#include "Platform/GlfwKeyMap.h"

#include <GLFW/glfw3.h>

namespace
{
int32 GGlfwRefCount = 0;

void OnGlfwError(int Code, const char* Description)
{
	PP_LOG(GLFW, Error, "GLFW error %d: %s", Code, Description);
}

bool AcquireGlfw()
{
	if (GGlfwRefCount == 0)
	{
		glfwSetErrorCallback(&OnGlfwError);
#if defined(PP_HEADLESS_PLATFORM)
		// Headless builds only contain GLFW's Null platform, which must be selected explicitly.
		glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
#endif
		if (glfwInit() != GLFW_TRUE)
		{
			return false;
		}
	}
	++GGlfwRefCount;
	return true;
}

void ReleaseGlfw()
{
	if (--GGlfwRefCount == 0)
	{
		glfwTerminate();
	}
}

FWindow* GetWindow(GLFWwindow* Native)
{
	return static_cast<FWindow*>(glfwGetWindowUserPointer(Native));
}
} // namespace

std::unique_ptr<FWindow> FWindow::Create(const FWindowDesc& Desc)
{
	if (Desc.Width <= 0 || Desc.Height <= 0)
	{
		PP_LOG(Window, Error, "Invalid window size %dx%d", Desc.Width, Desc.Height);
		return nullptr;
	}
	if (!AcquireGlfw())
	{
		PP_LOG(Window, Error, "Failed to initialise GLFW (no windowing system available?)");
		return nullptr;
	}

	glfwDefaultWindowHints();
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_RESIZABLE, Desc.bResizable ? GLFW_TRUE : GLFW_FALSE);
	glfwWindowHint(GLFW_VISIBLE, Desc.bVisible ? GLFW_TRUE : GLFW_FALSE);

	GLFWwindow* Native = glfwCreateWindow(Desc.Width, Desc.Height, Desc.Title.c_str(), nullptr, nullptr);
	if (Native == nullptr)
	{
		PP_LOG(Window, Error, "Failed to create window '%s'", Desc.Title.c_str());
		ReleaseGlfw();
		return nullptr;
	}

	std::unique_ptr<FWindow> Window(new FWindow());
	Window->Handle = Native;
	glfwSetWindowUserPointer(Native, Window.get());
	glfwSetKeyCallback(Native, &FWindow::OnKey);
	glfwSetMouseButtonCallback(Native, &FWindow::OnMouseButton);
	glfwSetCursorPosCallback(Native, &FWindow::OnCursorPosition);
	glfwSetScrollCallback(Native, &FWindow::OnScroll);
	glfwSetWindowFocusCallback(Native, &FWindow::OnFocus);
	return Window;
}

FWindow::~FWindow()
{
	if (Handle != nullptr)
	{
		glfwDestroyWindow(Handle);
		ReleaseGlfw();
	}
}

void FWindow::PollEvents()
{
	Input.BeginFrame();
	glfwPollEvents();
}

bool FWindow::ShouldClose() const
{
	return glfwWindowShouldClose(Handle) == GLFW_TRUE;
}

void FWindow::RequestClose()
{
	glfwSetWindowShouldClose(Handle, GLFW_TRUE);
}

void FWindow::CancelClose()
{
	glfwSetWindowShouldClose(Handle, GLFW_FALSE);
}

glm::ivec2 FWindow::GetSize() const
{
	int Width = 0;
	int Height = 0;
	glfwGetWindowSize(Handle, &Width, &Height);
	return glm::ivec2(Width, Height);
}

glm::ivec2 FWindow::GetFramebufferSize() const
{
	int Width = 0;
	int Height = 0;
	glfwGetFramebufferSize(Handle, &Width, &Height);
	return glm::ivec2(Width, Height);
}

double FWindow::GetTimeSeconds()
{
	return glfwGetTime();
}

void FWindow::OnKey(GLFWwindow* Window, int Key, int, int Action, int)
{
	if (Action == GLFW_REPEAT)
	{
		return;
	}
	GetWindow(Window)->Input.SetKey(MapGlfwKey(Key), Action == GLFW_PRESS);
}

void FWindow::OnMouseButton(GLFWwindow* Window, int Button, int Action, int)
{
	GetWindow(Window)->Input.SetMouseButton(MapGlfwMouseButton(Button), Action == GLFW_PRESS);
}

void FWindow::OnCursorPosition(GLFWwindow* Window, double X, double Y)
{
	GetWindow(Window)->Input.SetCursorPosition(glm::dvec2(X, Y));
}

void FWindow::OnScroll(GLFWwindow* Window, double OffsetX, double OffsetY)
{
	GetWindow(Window)->Input.AddScroll(glm::dvec2(OffsetX, OffsetY));
}

void FWindow::OnFocus(GLFWwindow* Window, int bFocused)
{
	if (bFocused == GLFW_FALSE)
	{
		GetWindow(Window)->Input.ReleaseAll();
	}
}
