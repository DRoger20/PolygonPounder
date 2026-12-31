#include "RenderFixture.h"

#include <array>
#include <cstdlib>
#include <vector>

namespace
{
/** A square around the Z axis that faces it, two triangles, HalfSize metres to each side. */
std::array<glm::vec3, 6> MakeSquare(float Z, float HalfSize)
{
	const glm::vec3 A(-HalfSize, -HalfSize, Z);
	const glm::vec3 B(HalfSize, -HalfSize, Z);
	const glm::vec3 C(HalfSize, HalfSize, Z);
	const glm::vec3 D(-HalfSize, HalfSize, Z);
	return {A, B, C, A, C, D};
}

bool IsColor(const FPixel& Pixel, int32 R, int32 G, int32 B)
{
	return std::abs(static_cast<int32>(Pixel.R) - R) <= 2 && std::abs(static_cast<int32>(Pixel.G) - G) <= 2 &&
		   std::abs(static_cast<int32>(Pixel.B) - B) <= 2;
}
} // namespace

TEST_CASE("A view's overlay is drawn over the scene where nothing hides it, blended, and seen from both sides")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	// Black, without a light, over the left half of the image, from Z = -1 to 1.
	Fixture.Renderer->SetAmbientColor(glm::vec3(0.0f));
	Fixture.AddBox(glm::vec3(-2.0f, 0.0f, 0.0f), glm::vec3(4.0f, 8.0f, 2.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	View.OverlayColor = glm::vec4(0.0f, 1.0f, 0.0f, 0.5f);
	const auto Render = [&]()
	{
		return Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View) &&
			   Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels);
	};
	constexpr uint32 Left = Size / 2 - 8;
	constexpr uint32 Right = Size / 2 + 8;
	constexpr uint32 Middle = Size / 2;

	REQUIRE(Render());
	CHECK(IsColor(Fixture.At(Left, Middle), 0, 0, 0));
	CHECK(IsColor(Fixture.At(Right, Middle), ClearR, ClearG, ClearB));

	// In front of the box: half of its colour over both halves, and nothing where it is not.
	std::array<glm::vec3, 6> Square = MakeSquare(1.5f, 1.0f);
	View.Overlay = Square;
	REQUIRE(Render());
	CHECK(IsColor(Fixture.At(Left, Middle), 0, 128, 0));
	CHECK(IsColor(Fixture.At(Right, Middle), ClearR / 2, 128 + ClearG / 2, ClearB / 2));
	CHECK(IsColor(Fixture.At(Size - 2, Middle), ClearR, ClearG, ClearB));

	// Behind the box, only what is beside it shows.
	Square = MakeSquare(-2.0f, 2.0f);
	REQUIRE(Render());
	CHECK(IsColor(Fixture.At(Left, Middle), 0, 0, 0));
	CHECK(IsColor(Fixture.At(Right, Middle), ClearR / 2, 128 + ClearG / 2, ClearB / 2));

	// Turned around.
	std::swap(Square[1], Square[2]);
	std::swap(Square[4], Square[5]);
	REQUIRE(Render());
	CHECK(IsColor(Fixture.At(Right, Middle), ClearR / 2, 128 + ClearG / 2, ClearB / 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("An overlay may have any number of corners: what is left over of a triangle is not drawn")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	View.OverlayColor = glm::vec4(1.0f);
	const std::array<glm::vec3, 6> Square = MakeSquare(0.0f, 1.0f);
	// More than the buffer starts with, and all of them the first triangle, below the diagonal.
	std::vector<glm::vec3> Corners;
	for (int32 Copy = 0; Copy < 200; ++Copy)
	{
		Corners.insert(Corners.end(), Square.begin(), Square.begin() + 3);
	}
	Corners.push_back(Square[3]);
	Corners.push_back(Square[4]);
	for (const size_t Count : {size_t{0}, size_t{2}, size_t{3}, Corners.size()})
	{
		CAPTURE(Count);
		View.Overlay = std::span<const glm::vec3>(Corners).first(Count);
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target, &View));
		REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
		const bool bDrawn = Count >= 3;
		CHECK(IsColor(Fixture.At(Size / 2 + 4, Size / 2 + 4),
					  bDrawn ? 255 : ClearR,
					  bDrawn ? 255 : ClearG,
					  bDrawn ? 255 : ClearB));
		CHECK(IsColor(Fixture.At(Size / 2 - 4, Size / 2 - 4), ClearR, ClearG, ClearB));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("An overlay's colour looks the same on sRGB targets")
{
	REQUIRE_RENDER_FIXTURE(Fixture);
	const nvrhi::TextureHandle Target =
		Fixture.Device->CreateRenderTarget(Size, Size, nvrhi::Format::SRGBA8_UNORM, "OverlayTest");
	REQUIRE(Target);
	const std::array<glm::vec3, 6> Square = MakeSquare(0.0f, 1.0f);
	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f));
	View.Overlay = Square;
	View.OverlayColor = glm::vec4(0.2f, 0.5f, 0.8f, 1.0f);
	REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Target, &View));
	REQUIRE(Fixture.Device->ReadbackTexture(Target, Fixture.Pixels));
	CHECK(IsColor(Fixture.At(Size / 2, Size / 2), 51, 128, 204));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
