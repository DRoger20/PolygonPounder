#include <doctest/doctest.h>

#include "Core/Log.h"
#include "Core/ProjectIcon.h"
#include "LogCapture.h"
#include "Platform/Application.h"
#include "Platform/ExecutablePath.h"
#include "Platform/GlfwGamepad.h"
#include "Platform/Window.h"

#include <GLFW/glfw3.h>

#include <string>

namespace
{
// Window tests need a windowing system (or GLFW's Null platform in headless builds). When neither is
// available creation fails cleanly and the tests are skipped instead of failing.
std::unique_ptr<FWindow> TryCreateWindow(const FWindowDesc& Desc)
{
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	std::unique_ptr<FWindow> Window = FWindow::Create(Desc);
	FLog::SetSink(nullptr);
	return Window;
}
} // namespace

TEST_CASE("Window rejects invalid sizes")
{
	FWindowDesc Desc;
	Desc.Width = 0;
	CHECK(TryCreateWindow(Desc) == nullptr);
	Desc.Width = 640;
	Desc.Height = -1;
	CHECK(TryCreateWindow(Desc) == nullptr);
}

TEST_CASE("Window opens, reports its size and closes on request")
{
	FWindowDesc Desc;
	Desc.Width = 320;
	Desc.Height = 200;
	Desc.bVisible = false;
	std::unique_ptr<FWindow> Window = TryCreateWindow(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}

	CHECK(Window->GetSize() == glm::ivec2(320, 200));
	CHECK(Window->GetFramebufferSize().x > 0);
	CHECK_FALSE(Window->ShouldClose());
	Window->PollEvents();
	CHECK_FALSE(Window->GetInput().IsKeyDown(EKey::A));
	CHECK(Window->GetInput().GetScreenSize() == glm::dvec2(320.0, 200.0));

	Window->RequestClose();
	CHECK(Window->ShouldClose());
	Window->CancelClose();
	CHECK_FALSE(Window->ShouldClose());
}

TEST_CASE("A window takes an icon, in several sizes or none")
{
	FWindowDesc Desc;
	Desc.bVisible = false;
	Desc.Icon = MakeIconImages(FImageData::CreateSolid(64, 64, FColor8{255, 128, 0, 255}));
	const FScopedLogCapture Capture;
	const std::unique_ptr<FWindow> Window = FWindow::Create(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}
	// Images that are none are left out, and an empty list is the system's icon again.
	Window->SetIcon({FImageData{}, FImageData::CreateSolid(16, 16, FColor8{})});
	Window->SetIcon({});
	// GLFW logs what it cannot do.
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
}

TEST_CASE("A window fills the monitor when fullscreen, and goes back to its size afterwards")
{
	FWindowDesc Desc;
	Desc.Width = 320;
	Desc.Height = 200;
	Desc.bVisible = false;
	Desc.bFullscreen = true;
	std::unique_ptr<FWindow> Window = TryCreateWindow(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}
	REQUIRE(Window->IsFullscreen());
	CHECK(Window->GetSize() != glm::ivec2(320, 200));
	CHECK(Window->SetFullscreen(true));

	CHECK(Window->SetFullscreen(false));
	CHECK_FALSE(Window->IsFullscreen());
	CHECK(Window->GetSize() == glm::ivec2(320, 200));
	CHECK(Window->SetFullscreen(true));
	CHECK(Window->IsFullscreen());
}

TEST_CASE("A window captures the mouse and lets it go")
{
	FWindowDesc Desc;
	Desc.Width = 320;
	Desc.Height = 200;
	Desc.bVisible = false;
	std::unique_ptr<FWindow> Window = TryCreateWindow(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}
	CHECK_FALSE(Window->IsCursorCaptured());
	Window->SetCursorCaptured(true);
	CHECK(Window->IsCursorCaptured());
	Window->PollEvents();
	CHECK(Window->GetInput().GetCursorDelta() == glm::dvec2(0.0));
	Window->SetCursorCaptured(true);
	CHECK(Window->IsCursorCaptured());
	Window->SetCursorCaptured(false);
	CHECK_FALSE(Window->IsCursorCaptured());
}

TEST_CASE("A press says where the cursor is, and losing the focus lets go of the mouse without a place to click")
{
	FWindowDesc Desc;
	Desc.bVisible = false;
	std::unique_ptr<FWindow> Window = TryCreateWindow(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}
	// What GLFW calls.
	GLFWwindow* Handle = Window->GetNativeHandle();
	const GLFWmousebuttonfun OnMouseButton = glfwSetMouseButtonCallback(Handle, nullptr);
	const GLFWwindowfocusfun OnFocus = glfwSetWindowFocusCallback(Handle, nullptr);
	const FInputState& Input = Window->GetInput();
	CHECK_FALSE(Input.HasCursorPosition());
	OnMouseButton(Handle, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
	CHECK(Input.IsMouseButtonDown(EMouseButton::Left));
	CHECK(Input.HasCursorPosition());
	CHECK(Input.GetCursorDelta() == glm::dvec2(0.0));

	// GLFW tells of the buttons it lets go of after the focus.
	OnFocus(Handle, GLFW_FALSE);
	OnMouseButton(Handle, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
	CHECK(Input.WasMouseButtonReleased(EMouseButton::Left));
	CHECK_FALSE(Input.HasCursorPosition());

	// A captured mouse is nowhere on the screen.
	Window->SetCursorCaptured(true);
	OnMouseButton(Handle, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
	CHECK_FALSE(Input.HasCursorPosition());
}

TEST_CASE("The system is asked about gamepads, and those that are connected can be read")
{
	FWindowDesc Desc;
	Desc.bVisible = false;
	std::unique_ptr<FWindow> Window = TryCreateWindow(Desc);
	if (!Window)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}
	FScopedLogCapture Log;
	if (!CanReadGlfwGamepads())
	{
		MESSAGE("This system cannot be asked about gamepads - skipped");
		return;
	}
	// Whatever is connected to this computer, asking again and again says nothing in the log.
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Window->PollEvents();
		for (const GLFWgamepadstate& Gamepad : ReadGlfwGamepads())
		{
			for (const float Axis : Gamepad.axes)
			{
				CHECK(Axis >= -1.0f);
				CHECK(Axis <= 1.0f);
			}
		}
	}
	CHECK(Log.Count("GLFW error") == 0);
}

TEST_CASE("Windows can be created again after all were destroyed")
{
	FWindowDesc Desc;
	Desc.bVisible = false;
	{
		std::unique_ptr<FWindow> First = TryCreateWindow(Desc);
		if (!First)
		{
			MESSAGE("No windowing system available - skipped");
			return;
		}
	}
	CHECK(TryCreateWindow(Desc) != nullptr);
}

TEST_CASE("Application runs the requested number of frames through the engine loop")
{
	class FCountingSystem : public FSystem
	{
	public:
		explicit FCountingSystem(int32& InCounter) : Counter(InCounter) {}

		void OnUpdate(FScene&, double) override { ++Counter; }

	private:
		int32& Counter;
	};

	FWindowDesc Desc;
	Desc.bVisible = false;
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	std::unique_ptr<FApplication> Application = FApplication::Create(Desc);
	FLog::SetSink(nullptr);
	if (!Application)
	{
		MESSAGE("No windowing system available - skipped");
		return;
	}

	int32 UpdateCount = 0;
	Application->GetLoop().AddSystem(std::make_unique<FCountingSystem>(UpdateCount));

	CHECK(Application->Run(5) == 5);
	CHECK(UpdateCount == 5);
	CHECK(Application->GetLoop().GetFrameCount() == 5);

	Application->GetWindow().RequestClose();
	CHECK(Application->Run(5) == 0);
}

TEST_CASE("The executable path names the running test program")
{
	const std::filesystem::path Path = GetExecutablePath();
	REQUIRE_FALSE(Path.empty());
	CHECK(Path.is_absolute());
	CHECK(std::filesystem::is_regular_file(Path));
	const std::u8string Stem = Path.stem().u8string();
	CHECK(std::string(Stem.begin(), Stem.end()) == "PolygonPounderTests");
	CHECK(std::filesystem::is_directory(Path.parent_path()));
}