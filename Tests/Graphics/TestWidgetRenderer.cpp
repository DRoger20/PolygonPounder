#include "GraphicsTestUtils.h"

#include "Core/Font.h"
#include "Graphics/Renderer.h"

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
/** A quarter of the interface's reference screen: a pixel is four widget units. */
constexpr uint32 Size = 270;
constexpr float UnitsPerPixel = 4.0f;

constexpr glm::vec4 Red(1.0f, 0.0f, 0.0f, 1.0f);
constexpr glm::vec4 White(1.0f);

/** A scene with a black background and nothing but widgets over it. */
struct FWidgetFixture
{
	explicit FWidgetFixture(std::unique_ptr<FRenderDevice> InDevice) : Device(std::move(InDevice))
	{
		Renderer = FRenderer::Create(*Device);
		REQUIRE(Renderer != nullptr);
		Target = CreateTarget(nvrhi::Format::RGBA8_UNORM);
		const FEntity Camera = Scene.CreateEntity("Camera");
		Scene.GetRegistry().AddComponent<FCameraComponent>(Camera).ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	}

	nvrhi::TextureHandle CreateTarget(nvrhi::Format Format)
	{
		nvrhi::TextureHandle Texture = Device->CreateRenderTarget(Size, Size, Format, "WidgetTest");
		REQUIRE(Texture);
		return Texture;
	}

	/** A widget held by its top left corner, in pixels of the target. */
	FEntity AddWidget(const glm::vec2& Position, const glm::vec2& WidgetSize, FEntity Parent = NullEntity)
	{
		const FEntity Entity = Scene.CreateEntity("Widget");
		FWidgetComponent Widget;
		Widget.Position = Position * UnitsPerPixel;
		Widget.Size = WidgetSize * UnitsPerPixel;
		Scene.GetRegistry().AddComponent<FWidgetComponent>(Entity, Widget);
		if (!Parent.IsNull())
		{
			REQUIRE(Scene.SetParent(Entity, Parent));
		}
		return Entity;
	}

	FImageComponent& AddImage(FEntity Entity, const glm::vec4& Color)
	{
		FImageComponent& Image = Scene.GetRegistry().AddComponent<FImageComponent>(Entity);
		Image.Color = Color;
		return Image;
	}

	/** Text with an em size in pixels of the target. */
	FTextBlockComponent& AddText(FEntity Entity, std::string Text, float FontSize)
	{
		FTextBlockComponent& Block = Scene.GetRegistry().AddComponent<FTextBlockComponent>(Entity);
		Block.Text = std::move(Text);
		Block.FontSize = FontSize * UnitsPerPixel;
		return Block;
	}

	void Render(const FRenderView* View = nullptr)
	{
		REQUIRE(Renderer->Render(Scene, Target, View));
		REQUIRE(Device->ReadbackTexture(Target, Pixels));
	}

	FPixel At(uint32 X, uint32 Y) const { return GetPixel(Pixels, Size, X, Y); }

	/** The box around the pixels that are not black: its first and last columns and rows. */
	glm::ivec4 GetInk() const
	{
		glm::ivec4 Box(static_cast<int32>(Size), static_cast<int32>(Size), -1, -1);
		for (uint32 Y = 0; Y < Size; ++Y)
		{
			for (uint32 X = 0; X < Size; ++X)
			{
				const FPixel Pixel = At(X, Y);
				if (Pixel.R > 64 || Pixel.G > 64 || Pixel.B > 64)
				{
					const glm::ivec2 Here(static_cast<int32>(X), static_cast<int32>(Y));
					Box = glm::ivec4(glm::min(glm::ivec2(Box), Here), glm::max(glm::ivec2(Box.z, Box.w), Here));
				}
			}
		}
		return Box;
	}

	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	FScene Scene;
	nvrhi::TextureHandle Target;
	std::vector<uint8> Pixels;
};

#define REQUIRE_WIDGET_FIXTURE(Name)                                                                                   \
	REQUIRE_TEST_DEVICE(Name##Device);                                                                                 \
	FWidgetFixture Name(std::move(Name##Device))

std::vector<uint8> GetRobotoBytes()
{
	const std::span<const uint8> Data = GetDefaultFontData();
	return std::vector<uint8>(Data.begin(), Data.end());
}
} // namespace

TEST_CASE("Images fill their widget to the pixel, later ones over earlier ones")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Panel = Fixture.AddWidget(glm::vec2(50.0f, 100.0f), glm::vec2(60.0f, 40.0f));
	Fixture.AddImage(Panel, Red);
	const FEntity Child = Fixture.AddWidget(glm::vec2(10.0f), glm::vec2(20.0f, 10.0f), Panel);
	Fixture.AddImage(Child, glm::vec4(0.0f, 0.5f, 1.0f, 0.5f));
	// Made last, but laid over by nothing and over nothing: a widget that shows nothing changes nothing.
	Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(270.0f));
	Fixture.Render();

	CHECK(PixelNear(Fixture.At(50, 100), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(109, 139), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(49, 100), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(50, 99), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(110, 139), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(109, 140), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(60, 110), 128, 64, 128, 1));
	CHECK(PixelNear(Fixture.At(79, 119), 128, 64, 128, 1));
	CHECK(PixelNear(Fixture.At(80, 119), 255, 0, 0, 1));

	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Panel).bVisible = false;
	Fixture.Render();
	CHECK(Fixture.GetInk().z == -1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Graphics drivers have nothing to say about how the interface is drawn")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Entity = Fixture.AddWidget(glm::vec2(20.0f), glm::vec2(200.0f, 60.0f));
	Fixture.AddImage(Entity, Red);
	Fixture.AddText(Entity, "Play", 30.0f);
	// MoltenVK's messages are no validation errors, which are counted: they are only logged.
	const FScopedLogCapture Capture;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(25, 75), 255, 0, 0));
	CHECK_MESSAGE(Capture.Messages.empty(), Capture.Messages.front());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A button's image has the colour of its state")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Widget = Fixture.AddWidget(glm::vec2(50.0f), glm::vec2(60.0f, 40.0f));
	Fixture.AddImage(Widget, Red);
	FButtonComponent& Button = Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Widget);
	Button.HoveredColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	Button.PressedColor = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
	Button.DisabledColor = glm::vec4(1.0f, 1.0f, 1.0f, 0.5f);
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(80, 70), 255, 0, 0, 1));
	Button.State = EButtonState::Hovered;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(80, 70), 0, 255, 0, 1));
	Button.State = EButtonState::Pressed;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(80, 70), 0, 0, 255, 1));
	Button.bEnabled = false;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(80, 70), 128, 128, 128, 1));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Progress bars fill over their image and under their text, inside their border")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Widget = Fixture.AddWidget(glm::vec2(50.0f), glm::vec2(100.0f, 20.0f));
	FProgressBarComponent& Bar = Fixture.Scene.GetRegistry().AddComponent<FProgressBarComponent>(Widget);
	Bar.Percent = 0.5f;
	Bar.FillColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	Fixture.Render();
	CHECK(Fixture.GetInk() == glm::ivec4(50, 50, 99, 69));
	CHECK(PixelNear(Fixture.At(99, 60), 0, 255, 0, 1));

	Fixture.AddImage(Widget, Red);
	Bar.BorderPadding = glm::vec2(2.0f * UnitsPerPixel);
	Fixture.Render();
	// 96 pixels of bar between two borders of two.
	CHECK(PixelNear(Fixture.At(51, 60), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(52, 52), 0, 255, 0, 1));
	CHECK(PixelNear(Fixture.At(99, 67), 0, 255, 0, 1));
	CHECK(PixelNear(Fixture.At(100, 60), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(80, 51), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(80, 68), 255, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(149, 69), 255, 0, 0, 1));

	Fixture.AddText(Widget, "IIIIIIII", 16.0f).Color = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
	Fixture.Render();
	bool bBlueOverGreen = false;
	for (uint32 X = 52; X < 100; ++X)
	{
		bBlueOverGreen |= PixelNear(Fixture.At(X, 60), 0, 0, 255, 2);
	}
	CHECK(bBlueOverGreen);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A progress bar uncovers its texture rather than stretching it")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	// Red on the left, green on the right.
	FImageData Picture = FImageData::CreateSolid(8, 8, FColor8{255, 0, 0, 255});
	for (uint32 X = 4; X < 8; ++X)
	{
		for (uint32 Y = 0; Y < 8; ++Y)
		{
			Picture.SetPixel(X, Y, FColor8{0, 255, 0, 255});
		}
	}
	const FEntity Widget = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(80.0f));
	FProgressBarComponent& Bar = Fixture.Scene.GetRegistry().AddComponent<FProgressBarComponent>(Widget);
	Bar.FillTextureId = Fixture.Renderer->CreateTexture(Picture, false, true);
	Bar.FillColor = White;
	Bar.Percent = 0.75f;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(30, 40), 255, 0, 0, 2));
	CHECK(PixelNear(Fixture.At(50, 40), 0, 255, 0, 2));
	CHECK(PixelNear(Fixture.At(59, 40), 0, 255, 0, 2));
	CHECK(PixelNear(Fixture.At(60, 40), 0, 0, 0, 1));
	Bar.BarFillType = EProgressBarFillType::RightToLeft;
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(19, 40), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(20, 40), 255, 0, 0, 2));
	CHECK(PixelNear(Fixture.At(79, 40), 0, 255, 0, 2));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Images show their texture upright, tinted, and as its file looks on every target")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	// Orange above, transparent below.
	FImageData Picture = FImageData::CreateSolid(8, 8, FColor8{200, 100, 50, 255});
	for (uint32 X = 0; X < 8; ++X)
	{
		for (uint32 Y = 4; Y < 8; ++Y)
		{
			Picture.SetPixel(X, Y, FColor8{200, 100, 50, 0});
		}
	}
	const FEntity Left = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(80.0f));
	Fixture.AddImage(Left, White).TextureId = Fixture.Renderer->CreateTexture(Picture, false, true);
	const FEntity Right = Fixture.AddWidget(glm::vec2(100.0f, 0.0f), glm::vec2(80.0f));
	Fixture.AddImage(Right, glm::vec4(0.5f, 1.0f, 1.0f, 1.0f)).TextureId =
		Fixture.Renderer->CreateTexture(Picture, true, false);
	// A texture that does not exist is no texture.
	const FEntity Last = Fixture.AddWidget(glm::vec2(200.0f, 0.0f), glm::vec2(20.0f));
	Fixture.AddImage(Last, glm::vec4(0.25f, 0.5f, 0.75f, 1.0f)).TextureId = 1234;

	for (const nvrhi::Format Format : {nvrhi::Format::RGBA8_UNORM, nvrhi::Format::SRGBA8_UNORM})
	{
		Fixture.Target = Fixture.CreateTarget(Format);
		Fixture.Render();
		CHECK(PixelNear(Fixture.At(40, 10), 200, 100, 50, 2));
		CHECK(PixelNear(Fixture.At(40, 70), 0, 0, 0, 2));
		CHECK(PixelNear(Fixture.At(140, 10), 100, 100, 50, 2));
		CHECK(PixelNear(Fixture.At(210, 10), 64, 128, 191, 2));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Text is drawn in its colour where its widget and alignment put it")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Label = Fixture.AddWidget(glm::vec2(30.0f, 40.0f), glm::vec2(200.0f, 150.0f));
	// A capital I: one upright bar, about as high as 0.7 of the em.
	FTextBlockComponent& Text = Fixture.AddText(Label, "I", 100.0f);
	Text.Color = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f);
	Fixture.Render();
	const glm::ivec4 Ink = Fixture.GetInk();
	const int32 Height = Ink.w - Ink.y + 1;
	const int32 Width = Ink.z - Ink.x + 1;
	CHECK(Height > 65);
	CHECK(Height < 75);
	CHECK(Width > 8);
	CHECK(Width < 25);
	CHECK(Ink.x >= 30);
	CHECK(Ink.x < 50);
	CHECK(Ink.y > 40);
	CHECK(Ink.w < 190);
	const glm::ivec2 Middle((Ink.x + Ink.z) / 2, (Ink.y + Ink.w) / 2);
	CHECK(PixelNear(Fixture.At(static_cast<uint32>(Middle.x), static_cast<uint32>(Middle.y)), 255, 128, 64, 2));
	// Sharp: two pixels from the bar's edge there is nothing of it, and its foot is on a pixel's edge.
	CHECK(PixelNear(Fixture.At(static_cast<uint32>(Ink.x - 2), static_cast<uint32>(Middle.y)), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(static_cast<uint32>(Middle.x), static_cast<uint32>(Ink.w + 2)), 0, 0, 0, 1));
	CHECK(Fixture.At(static_cast<uint32>(Middle.x), static_cast<uint32>(Ink.w)).R > 200);

	// The same colours on targets that encode what is written.
	const nvrhi::TextureHandle Plain = Fixture.Target;
	Fixture.Target = Fixture.CreateTarget(nvrhi::Format::SRGBA8_UNORM);
	Fixture.Render();
	CHECK(PixelNear(Fixture.At(static_cast<uint32>(Middle.x), static_cast<uint32>(Middle.y)), 255, 128, 64, 2));
	Fixture.Target = Plain;

	Text.Justification = ETextJustify::Right;
	Text.VerticalAlignment = EVerticalAlignment::Bottom;
	Fixture.Render();
	const glm::ivec4 Corner = Fixture.GetInk();
	CHECK(Corner.z < 230);
	CHECK(Corner.z > 210);
	CHECK(Corner.w > Ink.w + 20);
	CHECK(Corner.w < 190);
	CHECK(Corner.w - Corner.y + 1 == Height);

	Text.Justification = ETextJustify::Center;
	Text.VerticalAlignment = EVerticalAlignment::Center;
	Fixture.Render();
	const glm::ivec4 Center = Fixture.GetInk();
	CHECK((Center.x + Center.z) / 2 >= 128);
	CHECK((Center.x + Center.z) / 2 <= 131);
	CHECK(Center.y > Ink.y);
	CHECK(Center.y < Corner.y);

	// No text, no size and invisible text draw nothing.
	Text.FontSize = 0.0f;
	Fixture.Render();
	CHECK(Fixture.GetInk().z == -1);
	Text.FontSize = 100.0f;
	Text.Color.a = 0.0f;
	Fixture.Render();
	CHECK(Fixture.GetInk().z == -1);
	Text.Color.a = 1.0f;
	Text.Text.clear();
	Fixture.Render();
	CHECK(Fixture.GetInk().z == -1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Texts wrap in their widget, draw over its image and use the fonts that are loaded")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FFontId Font = Fixture.Renderer->LoadFont(GetRobotoBytes(), "Copy.ttf");
	CHECK(Fixture.Renderer->IsValidFont(Font));
	{
		FScopedLogCapture Capture;
		CHECK(Fixture.Renderer->LoadFont(std::vector<uint8>(100, uint8{1}), "Broken.ttf") == InvalidFontId);
		CHECK(Capture.Count("Broken.ttf is no TrueType or OpenType font") == 1);
	}
	CHECK_FALSE(Fixture.Renderer->IsValidFont(InvalidFontId));
	CHECK_FALSE(Fixture.Renderer->IsValidFont(Font + 1));

	const FEntity Label = Fixture.AddWidget(glm::vec2(20.0f), glm::vec2(100.0f, 200.0f));
	FTextBlockComponent& Text = Fixture.AddText(Label, "wide words wrap", 30.0f);
	Text.Color = Red;
	Fixture.Render();
	const glm::ivec4 OneLine = Fixture.GetInk();
	CHECK(OneLine.z > 120);
	const std::vector<uint8> Expected = Fixture.Pixels;

	// The same font from a file, and a font that does not exist, look the same as the engine's.
	for (const FFontId Same : {Font, FFontId{77}})
	{
		Text.FontId = Same;
		Fixture.Render();
		CHECK(Fixture.Pixels == Expected);
	}

	Text.bAutoWrapText = true;
	Fixture.Render();
	const glm::ivec4 Wrapped = Fixture.GetInk();
	CHECK(Wrapped.z <= 120);
	CHECK(Wrapped.w > OneLine.w + 30);

	Fixture.AddImage(Label, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
	Fixture.Render();
	const bool bRedOverBlue = std::any_of(reinterpret_cast<const FPixel*>(Fixture.Pixels.data()),
										  reinterpret_cast<const FPixel*>(Fixture.Pixels.data()) + Size * Size,
										  [](const FPixel& Pixel) { return Pixel.R > 250 && Pixel.B < 5; });
	CHECK(bRedOverBlue);
	CHECK(PixelNear(Fixture.At(21, 21), 0, 0, 255, 1));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The interface is drawn without a camera, and not in views that leave it out")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Box = Fixture.AddWidget(glm::vec2(100.0f), glm::vec2(50.0f));
	Fixture.AddImage(Box, White);

	FRenderView View;
	View.Camera.ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	Fixture.Render(&View);
	CHECK(Fixture.GetInk() == glm::ivec4(100, 100, 149, 149));
	View.bDrawWidgets = false;
	Fixture.Render(&View);
	CHECK(Fixture.GetInk().z == -1);

	// A menu needs no camera: it is drawn over the neutral colour, though there is still no view of the scene.
	Fixture.Scene.DestroyEntity(Fixture.Scene.FindEntityByName("Camera"));
	CHECK_FALSE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	CHECK(Fixture.GetInk() == glm::ivec4(100, 100, 149, 149));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Outlined widgets get a frame over everything, and clicks land on widgets before meshes")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Empty = Fixture.AddWidget(glm::vec2(20.0f), glm::vec2(100.0f, 50.0f));
	const FEntity Cover = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(200.0f, 60.0f));
	Fixture.AddImage(Cover, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));

	FRenderView View;
	View.CameraToWorld[3] = glm::vec4(0.0f, 0.0f, 5.0f, 1.0f);
	View.Camera.ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	View.Outlined = {Empty};
	View.OutlineColor = Red;
	View.OutlineWidth = 2;
	Fixture.Render(&View);
	for (const glm::uvec2& Framed :
		 {glm::uvec2(20, 20), glm::uvec2(21, 40), glm::uvec2(119, 69), glm::uvec2(118, 40), glm::uvec2(60, 68)})
	{
		CAPTURE(Framed.x);
		CAPTURE(Framed.y);
		CHECK(PixelNear(Fixture.At(Framed.x, Framed.y), 255, 0, 0, 1));
	}
	CHECK(PixelNear(Fixture.At(22, 22), 0, 0, 255, 1));
	CHECK(PixelNear(Fixture.At(19, 20), 0, 0, 255, 1));
	CHECK(PixelNear(Fixture.At(120, 69), 0, 0, 0, 1));
	CHECK(PixelNear(Fixture.At(60, 66), 0, 0, 0, 1));

	// A box as large as the view behind the interface.
	const FEntity Box = Fixture.Scene.CreateEntity("Box");
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Scale = glm::vec3(8.0f, 8.0f, 1.0f);
	Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Box).MeshId =
		Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
	const glm::uvec2 ViewSize(Size, Size);
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(50.0f, 30.0f)) == Cover);
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(50.0f, 65.0f)) == Box);
	View.bDrawWidgets = false;
	CHECK(Fixture.Renderer->Pick(Fixture.Scene, View, ViewSize, glm::vec2(50.0f, 30.0f)) == Box);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Meshes in front of a widget in the world hide it, where they are, and clicks go where it shows")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	FRenderView View;
	View.CameraToWorld[3] = glm::vec4(0.0f, 0.0f, 10.0f, 1.0f);
	View.Camera.FovYDegrees = 90.0f;
	View.Camera.ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
	const FMeshId BoxMesh = Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
	const auto AddBox = [&](const glm::vec3& Position, const glm::vec3& Scale)
	{
		const FEntity Box = Fixture.Scene.CreateEntity("Box");
		Registry.GetComponent<FTransformComponent>(Box).Position = Position;
		Registry.GetComponent<FTransformComponent>(Box).Scale = Scale;
		Registry.AddComponent<FMeshRendererComponent>(Box).MeshId = BoxMesh;
		return Box;
	};
	// Behind everything, so that clicks always land on something.
	const FEntity Back = AddBox(glm::vec3(0.0f, 0.0f, -5.0f), glm::vec3(60.0f, 60.0f, 1.0f));
	// 100 x 20 pixels in the middle of the view, whose right half is behind a box at first.
	const FEntity Tag = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(100.0f, 20.0f));
	Registry.GetComponent<FWidgetComponent>(Tag).Space = EWidgetSpace::World;
	Registry.GetComponent<FWidgetComponent>(Tag).Alignment = glm::vec2(0.5f);
	Fixture.AddImage(Tag, Red);
	const FEntity Front = AddBox(glm::vec3(5.0f, 0.0f, 2.0f), glm::vec3(10.0f, 10.0f, 1.0f));

	const auto IsRed = [&Fixture](uint32 X, uint32 Y) { return PixelNear(Fixture.At(X, Y), 255, 0, 0, 1); };
	const auto Pick = [&](float X, float Y)
	{ return Fixture.Renderer->Pick(Fixture.Scene, View, glm::uvec2(Size), glm::vec2(X, Y)); };
	Fixture.Render(&View);
	CHECK(IsRed(86, 126));
	CHECK(IsRed(130, 144));
	CHECK_FALSE(IsRed(84, 135));
	CHECK_FALSE(IsRed(140, 135));
	CHECK_FALSE(IsRed(184, 135));
	CHECK(Pick(100.0f, 135.0f) == Tag);
	CHECK(Pick(170.0f, 135.0f) == Front);
	CHECK(Pick(100.0f, 160.0f) == Back);

	// A text and a bar are hidden the same, and so are the widgets in it.
	Registry.RemoveComponent<FImageComponent>(Tag);
	Registry.AddComponent<FProgressBarComponent>(Tag).Percent = 1.0f;
	Registry.GetComponent<FProgressBarComponent>(Tag).FillColor = Red;
	Fixture.Render(&View);
	CHECK(IsRed(86, 126));
	CHECK_FALSE(IsRed(184, 135));
	Registry.RemoveComponent<FProgressBarComponent>(Tag);
	const FEntity Inner = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(100.0f, 20.0f), Tag);
	Fixture.AddImage(Inner, Red);
	Fixture.Render(&View);
	CHECK(IsRed(86, 126));
	CHECK_FALSE(IsRed(184, 135));
	CHECK(Pick(100.0f, 135.0f) == Inner);
	CHECK(Pick(170.0f, 135.0f) == Front);

	// Its frame, for the editor, shows all of it.
	View.Outlined = {Tag};
	View.OutlineColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	Fixture.Render(&View);
	CHECK(PixelNear(Fixture.At(184, 135), 0, 255, 0, 1));
	View.Outlined.clear();

	// Glass hides nothing: the widget is drawn over it, and takes the click.
	Registry.GetComponent<FMeshRendererComponent>(Front).AlphaMode = EAlphaMode::Blend;
	Registry.GetComponent<FMeshRendererComponent>(Front).BaseColor.a = 0.5f;
	Fixture.Render(&View);
	CHECK(IsRed(184, 135));
	CHECK(Pick(170.0f, 135.0f) == Inner);
	CHECK(Pick(170.0f, 160.0f) == Front);

	// One that shows through everything does, and so does one that is in front.
	Registry.GetComponent<FMeshRendererComponent>(Front).AlphaMode = EAlphaMode::Opaque;
	Registry.GetComponent<FWidgetComponent>(Tag).bHideBehindObjects = false;
	Fixture.Render(&View);
	CHECK(IsRed(184, 135));
	CHECK(Pick(170.0f, 135.0f) == Inner);
	Registry.GetComponent<FWidgetComponent>(Tag).bHideBehindObjects = true;
	Registry.GetComponent<FTransformComponent>(Tag).Position.z = 5.0f;
	Fixture.Render(&View);
	CHECK(IsRed(184, 135));
	CHECK(Pick(170.0f, 135.0f) == Inner);

	// The scene's own camera sees them too, and hides them alike.
	Registry.GetComponent<FTransformComponent>(Tag).Position.z = 0.0f;
	const FEntity Camera = Fixture.Scene.FindEntityByName("Camera");
	Registry.GetComponent<FTransformComponent>(Camera).Position.z = 10.0f;
	Registry.GetComponent<FCameraComponent>(Camera).FovYDegrees = 90.0f;
	Fixture.Render();
	CHECK(IsRed(86, 126));
	CHECK_FALSE(IsRed(184, 135));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The interface can change and grow from frame to frame")
{
	REQUIRE_WIDGET_FIXTURE(Fixture);
	const FEntity Label = Fixture.AddWidget(glm::vec2(0.0f), glm::vec2(270.0f));
	FTextBlockComponent& Text = Fixture.AddText(Label, "", 12.0f);
	Text.bAutoWrapText = true;
	// New glyphs are added to the atlas, and more of them than the first buffer holds are drawn.
	for (int32 Frame = 0; Frame < 40; ++Frame)
	{
		for (int32 Index = 0; Index < 20; ++Index)
		{
			Text.Text += static_cast<char>('!' + (Frame * 20 + Index) % 90);
		}
		Text.Text += ' ';
		REQUIRE(Fixture.Renderer->Render(Fixture.Scene, Fixture.Target));
		Fixture.Device->EndOffscreenFrame();
	}
	REQUIRE(Fixture.Device->ReadbackTexture(Fixture.Target, Fixture.Pixels));
	const glm::ivec4 Ink = Fixture.GetInk();
	CHECK(Ink.w - Ink.y > 200);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
