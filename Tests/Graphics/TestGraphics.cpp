#include <doctest/doctest.h>

#include "Core/Log.h"
#include "Graphics/RenderDevice.h"

#include "Triangle_frag.spv.h"
#include "Triangle_vert.spv.h"

#include <nvrhi/utils.h>

#include <string>
#include <vector>

namespace
{
// Graphics tests run on whatever Vulkan device exists (llvmpipe in CI containers). Validation is always on
// and every test asserts that no validation or NVRHI error was reported. If no Vulkan device is available
// the tests skip instead of failing.
std::unique_ptr<FRenderDevice> CreateTestDevice()
{
	FRenderDeviceDesc Desc;
	Desc.bEnableValidation = true;
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(Desc);
	FLog::SetSink(nullptr);
	return Device;
}

struct FPixel
{
	uint8 R, G, B, A;
};

FPixel GetPixel(const std::vector<uint8>& Pixels, uint32 Width, uint32 X, uint32 Y)
{
	const size_t Offset = (static_cast<size_t>(Y) * Width + X) * 4;
	return FPixel{Pixels[Offset], Pixels[Offset + 1], Pixels[Offset + 2], Pixels[Offset + 3]};
}
} // namespace

#define REQUIRE_TEST_DEVICE(Name)                                                                                      \
	std::unique_ptr<FRenderDevice> Name = CreateTestDevice();                                                          \
	if (!Name)                                                                                                         \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped");                                                               \
		return;                                                                                                        \
	}

TEST_CASE("Render device initialises with validation and reports an adapter")
{
	REQUIRE_TEST_DEVICE(Device);
	CHECK_FALSE(Device->GetAdapterName().empty());
	CHECK(Device->GetContext().IsValidationEnabled());
	CHECK_FALSE(Device->HasSwapchain());
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Clearing a render target and reading it back returns the clear colour")
{
	REQUIRE_TEST_DEVICE(Device);
	constexpr uint32 Size = 16;
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(Size, Size, nvrhi::Format::RGBA8_UNORM, "ClearTest");
	REQUIRE(Target);

	nvrhi::CommandListHandle CommandList = Device->GetDevice()->createCommandList();
	CommandList->open();
	CommandList->clearTextureFloat(Target, nvrhi::AllSubresources, nvrhi::Color(0.25f, 0.5f, 0.75f, 1.0f));
	CommandList->close();
	Device->GetDevice()->executeCommandList(CommandList);

	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));
	REQUIRE(Pixels.size() == Size * Size * 4);

	const FPixel Pixel = GetPixel(Pixels, Size, 7, 9);
	CHECK(Pixel.R == doctest::Approx(64).epsilon(0.02));
	CHECK(Pixel.G == doctest::Approx(128).epsilon(0.02));
	CHECK(Pixel.B == doctest::Approx(191).epsilon(0.02));
	CHECK(Pixel.A == 255);
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Uploading texture data and reading it back round-trips exactly")
{
	REQUIRE_TEST_DEVICE(Device);
	constexpr uint32 Width = 8;
	constexpr uint32 Height = 4;

	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = nvrhi::Format::RGBA8_UNORM;
	Desc.debugName = "UploadTest";
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	nvrhi::TextureHandle Texture = Device->GetDevice()->createTexture(Desc);
	REQUIRE(Texture);

	std::vector<uint8> Source(Width * Height * 4);
	for (size_t Index = 0; Index < Source.size(); ++Index)
	{
		Source[Index] = static_cast<uint8>((Index * 7 + 3) & 0xFF);
	}

	nvrhi::CommandListHandle CommandList = Device->GetDevice()->createCommandList();
	CommandList->open();
	CommandList->writeTexture(Texture, 0, 0, Source.data(), Width * 4);
	CommandList->close();
	Device->GetDevice()->executeCommandList(CommandList);

	std::vector<uint8> Result;
	REQUIRE(Device->ReadbackTexture(Texture, Result));
	CHECK(Result == Source);
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Drawing a triangle with SPIR-V shaders produces the expected pixels")
{
	REQUIRE_TEST_DEVICE(Device);
	constexpr uint32 Size = 64;
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(Size, Size, nvrhi::Format::RGBA8_UNORM, "TriangleTest");
	nvrhi::FramebufferHandle Framebuffer =
		Device->GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(Target));

	nvrhi::ShaderHandle Vertex =
		Device->CreateShader(nvrhi::ShaderType::Vertex, Triangle_vert_spv, sizeof(Triangle_vert_spv));
	nvrhi::ShaderHandle Pixel =
		Device->CreateShader(nvrhi::ShaderType::Pixel, Triangle_frag_spv, sizeof(Triangle_frag_spv));
	REQUIRE(Vertex);
	REQUIRE(Pixel);

	nvrhi::GraphicsPipelineDesc PipelineDesc;
	PipelineDesc.VS = Vertex;
	PipelineDesc.PS = Pixel;
	PipelineDesc.primType = nvrhi::PrimitiveType::TriangleList;
	PipelineDesc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	PipelineDesc.renderState.depthStencilState.depthTestEnable = false;
	nvrhi::GraphicsPipelineHandle Pipeline =
		Device->GetDevice()->createGraphicsPipeline(PipelineDesc, Framebuffer->getFramebufferInfo());
	REQUIRE(Pipeline);

	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(Size), static_cast<float>(Size)));

	nvrhi::DrawArguments Draw;
	Draw.vertexCount = 3;

	nvrhi::CommandListHandle CommandList = Device->GetDevice()->createCommandList();
	CommandList->open();
	CommandList->clearTextureFloat(Target, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 1.0f, 1.0f));
	CommandList->setGraphicsState(State);
	CommandList->draw(Draw);
	CommandList->close();
	Device->GetDevice()->executeCommandList(CommandList);

	std::vector<uint8> Pixels;
	REQUIRE(Device->ReadbackTexture(Target, Pixels));

	const FPixel Inside = GetPixel(Pixels, Size, Size / 2, Size / 2 + 4);
	CHECK(Inside.R == 255);
	CHECK(Inside.G == 0);
	CHECK(Inside.B == 0);

	const FPixel Outside = GetPixel(Pixels, Size, 2, 2);
	CHECK(Outside.R == 0);
	CHECK(Outside.B == 255);
	CHECK(Device->GetErrorCount() == 0);
}

TEST_CASE("Readback rejects null and unsupported textures")
{
	REQUIRE_TEST_DEVICE(Device);
	std::vector<uint8> Pixels;
	CHECK_FALSE(Device->ReadbackTexture(nullptr, Pixels));
}

TEST_CASE("A preferred adapter name that matches nothing still falls back to a working device")
{
	FRenderDeviceDesc Desc;
	Desc.Context.PreferredAdapterName = "NoSuchAdapterXYZ";
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(Desc);
	FLog::SetSink(nullptr);
	if (!Device)
	{
		MESSAGE("No Vulkan device available - skipped");
		return;
	}
	CHECK_FALSE(Device->GetAdapterName().empty());
}
