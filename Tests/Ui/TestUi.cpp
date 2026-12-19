#include "../Graphics/GraphicsTestUtils.h"

#include "Ui/UiContext.h"

#include <imgui.h>

#include <cstdlib>

namespace
{
constexpr uint32 Size = 64;

/** A test device, a UI context without a window, and a cleared offscreen target. */
struct FUiFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FUiContext> Ui;
	nvrhi::TextureHandle Target;
	std::vector<uint8> Pixels;

	bool Init(nvrhi::Format Format = nvrhi::Format::RGBA8_UNORM)
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		Ui = FUiContext::Create(*Device, nullptr);
		REQUIRE(Ui != nullptr);
		Target = Device->CreateRenderTarget(Size, Size, Format, "UiTest");
		REQUIRE(Target);
		Clear(Target, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		return true;
	}

	~FUiFixture()
	{
		// The UI context must go before the device its renderer uses.
		Ui.reset();
	}

	FUiFixture() = default;
	FUiFixture(const FUiFixture&) = delete;
	FUiFixture& operator=(const FUiFixture&) = delete;

	void Clear(nvrhi::ITexture* Texture, const nvrhi::Color& Color)
	{
		nvrhi::CommandListHandle CommandList = Device->GetDevice()->createCommandList();
		CommandList->open();
		CommandList->clearTextureFloat(Texture, nvrhi::AllSubresources, Color);
		CommandList->close();
		Device->GetDevice()->executeCommandList(CommandList);
	}

	void BeginFrame() { Ui->BeginFrame(1.0 / 60.0, glm::ivec2(Size)); }

	void RenderAndRead()
	{
		Ui->Render(Target);
		REQUIRE(Device->ReadbackTexture(Target, Pixels));
	}

	FPixel At(uint32 X, uint32 Y) const { return GetPixel(Pixels, Size, X, Y); }
};

#define REQUIRE_UI_FIXTURE(Name, ...)                                                                                  \
	FUiFixture Name;                                                                                                   \
	if (!Name.Init(__VA_ARGS__))                                                                                       \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
} // namespace

TEST_CASE("The ImGui renderer draws shapes over the target and creates the font atlas")
{
	REQUIRE_UI_FIXTURE(Fixture);
	Fixture.BeginFrame();
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(8, 8), ImVec2(24, 24), IM_COL32(255, 0, 0, 255));
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(32, 8), ImVec2(48, 24), IM_COL32(0, 0, 255, 128));
	Fixture.RenderAndRead();

	CHECK(PixelNear(Fixture.At(16, 16), 255, 0, 0));
	// Half transparent blue blends over the black target.
	CHECK(PixelNear(Fixture.At(40, 16), 0, 0, 128, 2));
	// The rest of the target keeps what it held: UI draws over a frame, it does not clear it.
	CHECK(PixelNear(Fixture.At(4, 40), 0, 0, 0));
	CHECK(PixelNear(Fixture.At(16, 30), 0, 0, 0));
	CHECK(Fixture.Ui->GetRenderer().GetNumManagedTextures() == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("ImGui images show engine textures, and clip rectangles cut drawing off")
{
	REQUIRE_UI_FIXTURE(Fixture);
	nvrhi::TextureHandle Green = Fixture.Device->CreateRenderTarget(4, 4, nvrhi::Format::RGBA8_UNORM, "Green");
	Fixture.Clear(Green, nvrhi::Color(0.0f, 1.0f, 0.0f, 1.0f));

	Fixture.BeginFrame();
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList();
	DrawList->AddImage(FImGuiRenderer::GetTextureId(Green), ImVec2(32, 32), ImVec2(48, 48));
	DrawList->PushClipRect(ImVec2(0, 32), ImVec2(16, 64));
	DrawList->AddRectFilled(ImVec2(0, 32), ImVec2(32, 64), IM_COL32(255, 255, 255, 255));
	DrawList->PopClipRect();
	Fixture.RenderAndRead();

	CHECK(PixelNear(Fixture.At(40, 40), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(8, 48), 255, 255, 255));
	// The rectangle reaches x = 32, but the clip rectangle ends at 16.
	CHECK(PixelNear(Fixture.At(24, 48), 0, 0, 0));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Draw lists with odd numbers of indices draw, one after another")
{
	REQUIRE_UI_FIXTURE(Fixture);
	Fixture.BeginFrame();
	// One triangle has 3 indices, so the 16-bit indices of the next list start halfway into a 4-byte word.
	ImGui::GetBackgroundDrawList()->AddTriangleFilled(
		ImVec2(4, 4), ImVec2(28, 4), ImVec2(4, 28), IM_COL32(255, 0, 0, 255));
	ImGui::GetForegroundDrawList()->AddTriangleFilled(
		ImVec2(36, 4), ImVec2(60, 4), ImVec2(36, 28), IM_COL32(0, 255, 0, 255));
	ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(8, 40), ImVec2(24, 56), IM_COL32(0, 0, 255, 255));
	REQUIRE(ImGui::GetBackgroundDrawList()->IdxBuffer.Size % 2 == 1);
	Fixture.RenderAndRead();

	CHECK(PixelNear(Fixture.At(8, 8), 255, 0, 0));
	CHECK(PixelNear(Fixture.At(40, 8), 0, 255, 0));
	CHECK(PixelNear(Fixture.At(16, 48), 0, 0, 255));
	// Past each triangle's long side.
	CHECK(PixelNear(Fixture.At(24, 24), 0, 0, 0));
	CHECK(PixelNear(Fixture.At(56, 24), 0, 0, 0));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("UI colours come out the same on sRGB targets")
{
	REQUIRE_UI_FIXTURE(Fixture, nvrhi::Format::SRGBA8_UNORM);
	Fixture.BeginFrame();
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(8, 8), ImVec2(24, 24), IM_COL32(128, 64, 200, 255));
	Fixture.RenderAndRead();
	// The shader linearises the colour and the target encodes it again, so the stored bytes are the authored ones.
	CHECK(PixelNear(Fixture.At(16, 16), 128, 64, 200, 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Windows, text and widgets render without validation errors")
{
	REQUIRE_UI_FIXTURE(Fixture);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Fixture.Clear(Fixture.Target, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		Fixture.BeginFrame();
		ImGui::SetNextWindowPos(ImVec2(0, 0));
		ImGui::SetNextWindowSize(ImVec2(64, 64));
		ImGui::Begin("Panel", nullptr, ImGuiWindowFlags_NoTitleBar);
		ImGui::TextUnformatted("Hello");
		ImGui::Button("OK");
		ImGui::End();
		Fixture.RenderAndRead();
	}
	// The window background covers the target.
	const FPixel Background = Fixture.At(60, 60);
	CHECK(Background.R + Background.G + Background.B > 30);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Only one UI context exists at a time, and a new one recreates the font atlas")
{
	REQUIRE_UI_FIXTURE(Fixture);
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK(FUiContext::Create(*Fixture.Device, nullptr) == nullptr);
	FLog::SetSink(nullptr);

	Fixture.Ui.reset();
	Fixture.Ui = FUiContext::Create(*Fixture.Device, nullptr);
	REQUIRE(Fixture.Ui != nullptr);
	Fixture.BeginFrame();
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(8, 8), ImVec2(24, 24), IM_COL32(0, 255, 0, 255));
	Fixture.RenderAndRead();
	CHECK(PixelNear(Fixture.At(16, 16), 0, 255, 0));
	CHECK(Fixture.Ui->GetRenderer().GetNumManagedTextures() == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A renderer needs a current ImGui context that has no renderer yet")
{
	REQUIRE_TEST_DEVICE(Device);
	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	ImGuiContext* const Previous = ImGui::GetCurrentContext();
	ImGui::SetCurrentContext(nullptr);
	CHECK(FImGuiRenderer::Create(*Device) == nullptr);

	ImGuiContext* Context = ImGui::CreateContext();
	{
		std::unique_ptr<FImGuiRenderer> First = FImGuiRenderer::Create(*Device);
		REQUIRE(First != nullptr);
		CHECK(FImGuiRenderer::Create(*Device) == nullptr);
		CHECK((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasTextures) != 0);
	}
	// Destroying the renderer detaches it, so the context can take another.
	CHECK((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasTextures) == 0);
	CHECK(FImGuiRenderer::Create(*Device) != nullptr);
	ImGui::DestroyContext(Context);
	ImGui::SetCurrentContext(Previous);
	FLog::SetSink(nullptr);
}
