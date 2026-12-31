#include "Platform/Window.h"

#include "Core/Log.h"
#include "Platform/GlfwGamepad.h"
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
	// Shown once it is the right size, so a fullscreen window does not first appear as a window.
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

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
	if (!Desc.Icon.empty())
	{
		Window->SetIcon(Desc.Icon);
	}
	if (Desc.bFullscreen)
	{
		Window->SetFullscreen(true);
	}
	if (Desc.bVisible)
	{
		glfwShowWindow(Native);
	}
	return Window;
}

void FWindow::SetIcon(const std::vector<FImageData>& Images)
{
	// GLFW calls it an error to give an icon to windows that cannot have one.
	const int Platform = glfwGetPlatform();
	if (Platform == GLFW_PLATFORM_COCOA || Platform == GLFW_PLATFORM_WAYLAND)
	{
		return;
	}
	std::vector<GLFWimage> Icons;
	for (const FImageData& Image : Images)
	{
		if (Image.IsValid())
		{
			// GLFW copies the pixels, which it takes as not const.
			Icons.push_back(GLFWimage{static_cast<int>(Image.Width),
									  static_cast<int>(Image.Height),
									  const_cast<unsigned char*>(Image.Pixels.data())});
		}
	}
	glfwSetWindowIcon(Handle, static_cast<int>(Icons.size()), Icons.empty() ? nullptr : Icons.data());
}

bool FWindow::SetFullscreen(bool bFullscreen)
{
	if (bFullscreen == IsFullscreen())
	{
		return true;
	}
	if (!bFullscreen)
	{
		glfwSetWindowMonitor(
			Handle, nullptr, WindowedPosition.x, WindowedPosition.y, WindowedSize.x, WindowedSize.y, 0);
		return true;
	}
	GLFWmonitor* Monitor = glfwGetPrimaryMonitor();
	const GLFWvidmode* Mode = Monitor != nullptr ? glfwGetVideoMode(Monitor) : nullptr;
	if (Mode == nullptr)
	{
		PP_LOG(Window, Warning, "There is no monitor to fill, so the game stays in a window");
		return false;
	}
	glfwGetWindowPos(Handle, &WindowedPosition.x, &WindowedPosition.y);
	glfwGetWindowSize(Handle, &WindowedSize.x, &WindowedSize.y);
	// The monitor's current mode, so its resolution does not change: GLFW then covers it with a borderless window.
	glfwSetWindowMonitor(Handle, Monitor, 0, 0, Mode->width, Mode->height, Mode->refreshRate);
	return true;
}

bool FWindow::IsFullscreen() const
{
	return glfwGetWindowMonitor(Handle) != nullptr;
}

void FWindow::SetCursorCaptured(bool bCaptured)
{
	if (bCaptured == bCursorCaptured)
	{
		return;
	}
	bCursorCaptured = bCaptured;
	glfwSetInputMode(Handle, GLFW_CURSOR, bCaptured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
	if (glfwRawMouseMotionSupported() == GLFW_TRUE)
	{
		glfwSetInputMode(Handle, GLFW_RAW_MOUSE_MOTION, bCaptured ? GLFW_TRUE : GLFW_FALSE);
	}
	Input.ForgetCursorPosition();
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
	Input.SetScreenSize(glm::dvec2(GetSize()));
	PollGamepads();
}

void FWindow::PollGamepads()
{
	// They have no focus of their own: without this, they would play a game that is behind other windows.
	if (glfwGetWindowAttrib(Handle, GLFW_FOCUSED) != GLFW_TRUE)
	{
		return;
	}
	if (!bCanReadGamepads)
	{
		bCanReadGamepads = CanReadGlfwGamepads();
	}
	if (*bCanReadGamepads)
	{
		ApplyGlfwGamepads(ReadGlfwGamepads(), Input);
	}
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
	FWindow& Self = *GetWindow(Window);
	if (Action == GLFW_PRESS && !Self.bCursorCaptured && !Self.Input.HasCursorPosition())
	{
		// It has not moved since the window got it back, but a press is somewhere.
		double X = 0.0;
		double Y = 0.0;
		glfwGetCursorPos(Window, &X, &Y);
		Self.Input.SetCursorPosition(glm::dvec2(X, Y));
	}
	Self.Input.SetMouseButton(MapGlfwMouseButton(Button), Action == GLFW_PRESS);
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
		// Without the cursor, that does not click the button of the game's interface it is on.
		FInputState& Input = GetWindow(Window)->Input;
		Input.ReleaseAll();
		Input.ForgetCursorPosition();
	}
}
