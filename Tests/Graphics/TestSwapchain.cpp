#include <doctest/doctest.h>

#include "GraphicsTestUtils.h"

#include "Core/Log.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/RenderSystem.h"
#include "Graphics/Renderer.h"
#include "Platform/Application.h"
#include "Platform/Window.h"

#include <GLFW/glfw3.h>

#include <string>

namespace
{
// Presentation needs a real windowing system with Vulkan support (for CI, an X server such as Xvfb plus a
// software Vulkan driver). When any piece is missing these tests skip instead of failing.
struct FWindowedFixture
{
	std::unique_ptr<FWindow> Window;
	std::unique_ptr<FRenderDevice> Device;
	std::string Failure;

	bool Init(int32 Width = 320, int32 Height = 200)
	{
		FScopedLogCapture Capture;
		FWindowDesc Desc;
		Desc.Width = Width;
		Desc.Height = Height;
		Window = FWindow::Create(Desc);
		if (Window)
		{
			FRenderDeviceDesc DeviceDesc;
			DeviceDesc.bEnableValidation = true;
			Device = FRenderDevice::Create(DeviceDesc, Window.get());
		}
		if (!Device)
		{
			Failure = Capture.GetErrors();
		}
		return Device != nullptr;
	}

	void RenderFrame(const nvrhi::Color& Color)
	{
		nvrhi::CommandListHandle CommandList = Device->GetDevice()->createCommandList();
		CommandList->open();
		CommandList->clearTextureFloat(Device->GetBackBuffer(), nvrhi::AllSubresources, Color);
		CommandList->close();
		Device->GetDevice()->executeCommandList(CommandList);
	}
};
} // namespace

#define REQUIRE_WINDOWED_DEVICE(Name)                                                                                  \
	FWindowedFixture Name;                                                                                             \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No presentable Vulkan setup available - skipped: " << Name.Failure);                                  \
		return;                                                                                                        \
	}

TEST_CASE("Swapchain renders and presents several frames without validation errors")
{
	REQUIRE_WINDOWED_DEVICE(Fixture);
	CHECK(Fixture.Device->HasSwapchain());
	CHECK(Fixture.Device->GetBackBufferFormat() != nvrhi::Format::UNKNOWN);

	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		Fixture.Window->PollEvents();
		REQUIRE(Fixture.Device->BeginFrame());
		REQUIRE(Fixture.Device->GetBackBuffer() != nullptr);
		REQUIRE(Fixture.Device->GetBackBufferFramebuffer() != nullptr);
		Fixture.RenderFrame(nvrhi::Color(0.1f * static_cast<float>(Frame % 10), 0.2f, 0.3f, 1.0f));
		CHECK(Fixture.Device->Present());
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Swapchain rebuilds itself whenever the window is resized")
{
	REQUIRE_WINDOWED_DEVICE(Fixture);

	for (const glm::ivec2& Size :
		 {glm::ivec2(320, 200), glm::ivec2(800, 500), glm::ivec2(480, 300), glm::ivec2(490, 600)})
	{
		CAPTURE(Size.x);
		glfwSetWindowSize(Fixture.Window->GetNativeHandle(), Size.x, Size.y);
		// Give the window system a few event-loop turns to apply the new size. Framebuffers can have more pixels.
		glm::ivec2 WindowSize(0);
		for (int32 Attempt = 0; Attempt < 50 && WindowSize != Size; ++Attempt)
		{
			Fixture.Window->PollEvents();
			glfwGetWindowSize(Fixture.Window->GetNativeHandle(), &WindowSize.x, &WindowSize.y);
		}
		if (WindowSize != Size)
		{
			MESSAGE("Window manager did not apply the resize - skipped");
			return;
		}

		// More frames than can be in flight, so that each size goes on with what the one before it left behind.
		for (int32 Frame = 0; Frame < 5; ++Frame)
		{
			Fixture.Window->PollEvents();
			REQUIRE(Fixture.Device->BeginFrame());
			const nvrhi::TextureDesc& BackBuffer = Fixture.Device->GetBackBuffer()->getDesc();
			CHECK(glm::ivec2(BackBuffer.width, BackBuffer.height) == Fixture.Window->GetFramebufferSize());
			Fixture.RenderFrame(nvrhi::Color(0.2f * static_cast<float>(Frame), 1.0f, 1.0f, 1.0f));
			CHECK(Fixture.Device->Present());
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("BeginFrame and Present are inert without a swapchain")
{
	FRenderDeviceDesc Desc;
	std::unique_ptr<FRenderDevice> Device;
	std::string Failure;
	{
		FScopedLogCapture Capture;
		Device = FRenderDevice::Create(Desc);
		Failure = Capture.GetErrors();
	}
	if (!Device)
	{
		MESSAGE("No Vulkan device available - skipped: " << Failure);
		return;
	}
	CHECK_FALSE(Device->BeginFrame());
	CHECK_FALSE(Device->Present());
	CHECK(Device->GetBackBuffer() == nullptr);
	CHECK(Device->GetBackBufferFramebuffer() == nullptr);
}

TEST_CASE("Application renders a scene to the window through the render system")
{
	std::unique_ptr<FApplication> Application;
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	std::string Failure;
	{
		FScopedLogCapture Capture;
		FWindowDesc WindowDesc;
		WindowDesc.Width = 320;
		WindowDesc.Height = 200;
		Application = FApplication::Create(WindowDesc);
		if (Application)
		{
			FRenderDeviceDesc DeviceDesc;
			DeviceDesc.bEnableValidation = true;
			Device = FRenderDevice::Create(DeviceDesc, &Application->GetWindow());
			if (Device)
			{
				Renderer = FRenderer::Create(*Device);
			}
		}
		Failure = Capture.GetErrors();
	}
	if (!Renderer)
	{
		MESSAGE("No presentable Vulkan setup available - skipped: " << Failure);
		return;
	}

	FScene& Scene = Application->GetScene();
	const FEntity Camera = Scene.CreateEntity("Camera");
	Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position = glm::vec3(0.0f, 0.0f, 4.0f);
	const FEntity Light = Scene.CreateEntity("Light");
	Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Light);
	const FEntity Cube = Scene.CreateEntity("Cube");
	Scene.GetRegistry().AddComponent<FMeshRendererComponent>(
		Cube,
		FMeshRendererComponent{Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f))), glm::vec4(1.0f)});

	FRenderSystem* RenderSystem = static_cast<FRenderSystem*>(
		Application->GetLoop().AddSystem(std::make_unique<FRenderSystem>(*Device, *Renderer)));

	CHECK(Application->Run(8) == 8);
	CHECK(RenderSystem->GetPresentedFrames() == 8);
	CHECK(Device->GetErrorCount() == 0);
}
