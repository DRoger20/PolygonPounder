#include <doctest/doctest.h>

#include "Core/Log.h"
#include "Platform/Application.h"
#include "Platform/ExecutablePath.h"
#include "Platform/Window.h"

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

	Window->RequestClose();
	CHECK(Window->ShouldClose());
	Window->CancelClose();
	CHECK_FALSE(Window->ShouldClose());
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