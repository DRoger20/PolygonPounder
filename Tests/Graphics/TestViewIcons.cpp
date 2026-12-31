#include "RenderFixture.h"

#include <array>
#include <cstdlib>

// Icons over the scene (FRenderView::Icons), as the editor shows lights with. TestWidgetLayout.cpp has where they are.

namespace
{
bool IsColor(const FPixel& Pixel, int32 R, int32 G, int32 B)
{
	return std::abs(static_cast<int32>(Pixel.R) - R) <= 2 && std::abs(static_cast<int32>(Pixel.G) - G) <= 2 &&
		   std::abs(static_cast<int32>(Pixel.B) - B) <= 2;
}

constexpr uint32 Middle = Size / 2;

/** A view from 1 m in front of a green icon at the origin, which is some 16 pixels large there. */
struct FIconFixture : FRenderFixture
{
	bool Init()
	{
		if (!FRenderFixture::Init())
		{
			return false;
		}
		Renderer->SetAmbientColor(glm::vec3(0.0f));
		View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		View.Camera.FovYDegrees = 90.0f;
		Icon = Scene.CreateEntity("Icon");
		FViewIcon Green;
		Green.Entity = Icon;
		Green.Color = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
		View.Icons = {Green};
		return true;
	}

	bool Render() { return Renderer->Render(Scene, Target, &View) && Device->ReadbackTexture(Target, Pixels); }

	FEntity Pick(uint32 X, uint32 Y) { return Renderer->Pick(Scene, View, glm::uvec2(Size), glm::vec2(X, Y) + 0.5f); }

	FEntity AddBlackBox(float Z)
	{
		return AddBox(glm::vec3(0.0f, 0.0f, Z), glm::vec3(0.2f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
	}

	FRenderView View;
	FEntity Icon;
};

#define REQUIRE_ICON_FIXTURE(Name)                                                                                     \
	FIconFixture Name;                                                                                                 \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
} // namespace

TEST_CASE("Icons are drawn and picked where nothing is in front of them")
{
	REQUIRE_ICON_FIXTURE(Fixture);
	REQUIRE(Fixture.Render());
	CHECK(IsColor(Fixture.At(Middle, Middle), 0, 255, 0));
	CHECK(IsColor(Fixture.At(Middle + Size / 4, Middle), ClearR, ClearG, ClearB));
	CHECK(Fixture.Pick(Middle, Middle) == Fixture.Icon);
	CHECK(Fixture.Pick(Middle + Size / 4, Middle).IsNull());

	// A box behind it is covered by it, one in front of it covers it.
	const FEntity Box = Fixture.AddBlackBox(-0.3f);
	REQUIRE(Fixture.Render());
	CHECK(IsColor(Fixture.At(Middle, Middle), 0, 255, 0));
	CHECK(Fixture.Pick(Middle, Middle) == Fixture.Icon);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Box).Position.z = 0.3f;
	REQUIRE(Fixture.Render());
	CHECK(IsColor(Fixture.At(Middle, Middle), 0, 0, 0));
	CHECK(Fixture.Pick(Middle, Middle) == Box);

	// The nearer one of two, whatever their order.
	Fixture.Scene.DestroyEntity(Box);
	FViewIcon Red;
	Red.Entity = Fixture.Scene.CreateEntity("Red");
	Red.Position = glm::vec3(0.0f, 0.0f, 0.5f);
	Red.Color = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	for (int32 Order = 0; Order < 2; ++Order)
	{
		CAPTURE(Order);
		Fixture.View.Icons.insert(Order == 0 ? Fixture.View.Icons.begin() : Fixture.View.Icons.end(), Red);
		REQUIRE(Fixture.Render());
		CHECK(IsColor(Fixture.At(Middle, Middle), 255, 0, 0));
		CHECK(Fixture.Pick(Middle, Middle) == Red.Entity);
		Fixture.View.Icons.erase(Order == 0 ? Fixture.View.Icons.begin() : Fixture.View.Icons.end() - 1);
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Outlined icons have the outline's colour, and widgets are over icons, which show without them")
{
	REQUIRE_ICON_FIXTURE(Fixture);
	Fixture.View.Outlined = {Fixture.Icon};
	REQUIRE(Fixture.Render());
	const glm::vec3 Outline = Fixture.View.OutlineColor * 255.0f;
	CHECK(IsColor(Fixture.At(Middle, Middle),
				  static_cast<int32>(Outline.r),
				  static_cast<int32>(Outline.g),
				  static_cast<int32>(Outline.b)));
	Fixture.View.Outlined.clear();

	const FEntity Panel = Fixture.Scene.CreateEntity("Panel");
	FWidgetComponent Widget;
	Widget.AnchorMax = glm::vec2(1.0f);
	Widget.Size = glm::vec2(0.0f);
	Fixture.Scene.GetRegistry().AddComponent<FWidgetComponent>(Panel, Widget);
	Fixture.Scene.GetRegistry().AddComponent<FImageComponent>(Panel).Color = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
	REQUIRE(Fixture.Render());
	CHECK(IsColor(Fixture.At(Middle, Middle), 0, 0, 255));
	CHECK(Fixture.Pick(Middle, Middle) == Panel);
	Fixture.View.bDrawWidgets = false;
	REQUIRE(Fixture.Render());
	CHECK(IsColor(Fixture.At(Middle, Middle), 0, 255, 0));
	CHECK(Fixture.Pick(Middle, Middle) == Fixture.Icon);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
