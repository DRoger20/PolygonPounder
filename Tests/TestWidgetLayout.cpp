#include "Core/Components.h"
#include "Core/WidgetLayout.h"

#include <doctest/doctest.h>

#include <limits>
#include <string>
#include <vector>

namespace
{
/** A screen where a widget unit is a pixel. */
const glm::vec2 Screen(1920.0f, 1080.0f);

FEntity AddWidget(FScene& Scene, const FWidgetComponent& Widget, FEntity Parent = NullEntity)
{
	const FEntity Entity = Scene.CreateEntity("Widget");
	Scene.GetRegistry().AddComponent<FWidgetComponent>(Entity, Widget);
	if (!Parent.IsNull())
	{
		REQUIRE(Scene.SetParent(Entity, Parent));
	}
	return Entity;
}

FWidgetComponent MakeWidget(const glm::vec2& Anchor, const glm::vec2& Position, const glm::vec2& Size)
{
	FWidgetComponent Widget;
	Widget.AnchorMin = Anchor;
	Widget.AnchorMax = Anchor;
	Widget.Position = Position;
	Widget.Size = Size;
	return Widget;
}

void CheckRect(const FWidgetRect& Rect, const glm::vec2& Min, const glm::vec2& Size)
{
	CHECK(Rect.Min.x == doctest::Approx(Min.x));
	CHECK(Rect.Min.y == doctest::Approx(Min.y));
	CHECK(Rect.Size.x == doctest::Approx(Size.x));
	CHECK(Rect.Size.y == doctest::Approx(Size.y));
}

std::vector<FEntity> GetOrder(const std::vector<FWidgetRect>& Layout)
{
	std::vector<FEntity> Order;
	for (const FWidgetRect& Rect : Layout)
	{
		Order.push_back(Rect.Entity);
	}
	return Order;
}
} // namespace

TEST_CASE("Widgets hang from their anchors by their alignment point")
{
	FScene Scene;
	CHECK(LayoutWidgets(Scene, Screen).empty());

	// The top left corner, the middle, and the bottom right one, each held by the same point of the widget.
	AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(10.0f, 20.0f), glm::vec2(300.0f, 100.0f)));
	FWidgetComponent Middle = MakeWidget(glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(300.0f, 100.0f));
	Middle.Alignment = glm::vec2(0.5f);
	AddWidget(Scene, Middle);
	FWidgetComponent Corner = MakeWidget(glm::vec2(1.0f), glm::vec2(-10.0f, -20.0f), glm::vec2(300.0f, 100.0f));
	Corner.Alignment = glm::vec2(1.0f);
	AddWidget(Scene, Corner);

	const std::vector<FWidgetRect> Layout = LayoutWidgets(Scene, Screen);
	REQUIRE(Layout.size() == 3);
	CheckRect(Layout[0], glm::vec2(10.0f, 20.0f), glm::vec2(300.0f, 100.0f));
	CheckRect(Layout[1], glm::vec2(810.0f, 490.0f), glm::vec2(300.0f, 100.0f));
	CheckRect(Layout[2], glm::vec2(1610.0f, 960.0f), glm::vec2(300.0f, 100.0f));
}

TEST_CASE("Widgets stretch between anchors that differ")
{
	FScene Scene;
	FWidgetComponent Bar;
	Bar.AnchorMin = glm::vec2(0.0f, 1.0f);
	Bar.AnchorMax = glm::vec2(1.0f, 1.0f);
	Bar.Alignment = glm::vec2(0.5f, 1.0f);
	// As wide as the screen but for 20 at each side, 60 high, 20 above the bottom.
	Bar.Size = glm::vec2(-40.0f, 60.0f);
	Bar.Position = glm::vec2(0.0f, -20.0f);
	AddWidget(Scene, Bar);

	CheckRect(LayoutWidgets(Scene, Screen).at(0), glm::vec2(20.0f, 1000.0f), glm::vec2(1880.0f, 60.0f));
	CheckRect(LayoutWidgets(Scene, glm::vec2(1080.0f)).at(0), glm::vec2(20.0f, 1000.0f), glm::vec2(1040.0f, 60.0f));

	// What would be less than nothing is nothing.
	Scene.GetRegistry().ForEach<FWidgetComponent>([](FEntity, FWidgetComponent& Widget)
												  { Widget.Size = glm::vec2(-5000.0f, -5.0f); });
	CHECK(LayoutWidgets(Scene, Screen).at(0).Size == glm::vec2(0.0f));
}

TEST_CASE("The interface scales with the screen's shortest side")
{
	CHECK(GetWidgetScale(glm::vec2(1920.0f, 1080.0f)) == 1.0f);
	CHECK(GetWidgetScale(glm::vec2(3840.0f, 2160.0f)) == 2.0f);
	CHECK(GetWidgetScale(glm::vec2(1080.0f, 1920.0f)) == 1.0f);
	CHECK(GetWidgetScale(glm::vec2(2560.0f, 1080.0f)) == 1.0f);
	CHECK(GetWidgetScale(glm::vec2(0.0f, 1080.0f)) == 0.0f);

	FScene Scene;
	FWidgetComponent Corner = MakeWidget(glm::vec2(1.0f), glm::vec2(-10.0f, -20.0f), glm::vec2(300.0f, 100.0f));
	Corner.Alignment = glm::vec2(1.0f);
	AddWidget(Scene, Corner);
	CheckRect(
		LayoutWidgets(Scene, glm::vec2(960.0f, 540.0f)).at(0), glm::vec2(805.0f, 480.0f), glm::vec2(150.0f, 50.0f));
}

TEST_CASE("Widgets are laid out in the closest widget above them, and drawn after it")
{
	FScene Scene;
	const FEntity Panel =
		AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(100.0f, 100.0f), glm::vec2(400.0f, 200.0f)));
	const FEntity Last = AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(10.0f)));
	// An entity without a widget in between changes nothing, wherever it is.
	const FEntity Group = Scene.CreateEntity("Group");
	Scene.GetRegistry().GetComponent<FTransformComponent>(Group).Position = glm::vec3(5.0f);
	REQUIRE(Scene.SetParent(Group, Panel));
	const FEntity Inner =
		AddWidget(Scene, MakeWidget(glm::vec2(1.0f, 0.5f), glm::vec2(-50.0f, 0.0f), glm::vec2(50.0f, 20.0f)), Group);
	const FEntity Sibling = AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(1.0f)), Panel);

	const std::vector<FWidgetRect> Layout = LayoutWidgets(Scene, Screen);
	CHECK(GetOrder(Layout) == std::vector<FEntity>{Panel, Inner, Sibling, Last});
	CheckRect(Layout.at(1), glm::vec2(450.0f, 200.0f), glm::vec2(50.0f, 20.0f));
	CheckRect(Layout.at(2), glm::vec2(100.0f, 100.0f), glm::vec2(1.0f));

	// A widget below an entity that is none is laid out on the screen.
	const FEntity Pawn = Scene.CreateEntity("Pawn");
	const FEntity Below = AddWidget(Scene, MakeWidget(glm::vec2(1.0f), glm::vec2(0.0f), glm::vec2(1.0f)), Pawn);
	const std::vector<FWidgetRect> WithPawn = LayoutWidgets(Scene, Screen);
	REQUIRE(WithPawn.size() == 5);
	CHECK(WithPawn.back().Entity == Below);
	CheckRect(WithPawn.back(), Screen, glm::vec2(1.0f));
}

TEST_CASE("Hidden widgets take the widgets below them with them")
{
	FScene Scene;
	const FEntity Panel = AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(100.0f)));
	AddWidget(Scene, FWidgetComponent{}, Panel);
	const FEntity Other = AddWidget(Scene, FWidgetComponent{});
	CHECK(LayoutWidgets(Scene, Screen).size() == 3);
	Scene.GetRegistry().GetComponent<FWidgetComponent>(Panel).bVisible = false;
	CHECK(GetOrder(LayoutWidgets(Scene, Screen)) == std::vector<FEntity>{Other});
}

TEST_CASE("The widget at a point is the topmost that shows something there")
{
	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Panel = AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(100.0f), glm::vec2(200.0f)));
	const FEntity Label =
		AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(50.0f), glm::vec2(100.0f, 20.0f)), Panel);
	const FEntity Frame = AddWidget(Scene, MakeWidget(glm::vec2(0.0f), glm::vec2(0.0f), Screen));
	const std::vector<FWidgetRect> Layout = LayoutWidgets(Scene, Screen);
	const auto Find = [&Scene, &Layout](float X, float Y) { return FindWidgetAt(Scene, Layout, glm::vec2(X, Y)); };

	// None of them shows anything yet.
	CHECK(Find(160.0f, 160.0f).IsNull());
	Registry.AddComponent<FImageComponent>(Panel);
	FTextBlockComponent Text;
	Text.Text = "Score";
	Registry.AddComponent<FTextBlockComponent>(Label, Text);
	CHECK(Find(160.0f, 160.0f) == Label);
	CHECK(Find(110.0f, 110.0f) == Panel);
	CHECK(Find(100.0f, 100.0f) == Panel);
	CHECK(Find(300.0f, 110.0f).IsNull());
	CHECK(Find(99.0f, 110.0f).IsNull());

	// Invisible images and texts let clicks through, as invisible parts of meshes do.
	Registry.AddComponent<FImageComponent>(Frame).Color.a = 0.0f;
	CHECK(Find(160.0f, 160.0f) == Label);
	Registry.GetComponent<FTextBlockComponent>(Label).Color.a = 0.0f;
	CHECK(Find(160.0f, 160.0f) == Panel);
	Registry.GetComponent<FTextBlockComponent>(Label).Color.a = 1.0f;
	Registry.GetComponent<FTextBlockComponent>(Label).Text.clear();
	CHECK(Find(160.0f, 160.0f) == Panel);
	Registry.GetComponent<FImageComponent>(Frame).Color.a = 0.5f;
	CHECK(Find(160.0f, 160.0f) == Frame);

	// A progress bar counts where it is empty too.
	Registry.GetComponent<FImageComponent>(Frame).Color.a = 0.0f;
	FProgressBarComponent& Bar = Registry.AddComponent<FProgressBarComponent>(Frame);
	CHECK(Find(160.0f, 160.0f) == Frame);
	Bar.FillColor.a = 0.0f;
	CHECK(Find(160.0f, 160.0f) == Panel);
	Registry.RemoveComponent<FProgressBarComponent>(Frame);

	// A button can be one without showing it, as one that lights up when the cursor comes.
	CHECK(Find(160.0f, 160.0f) == Panel);
	Registry.AddComponent<FButtonComponent>(Frame);
	CHECK(Find(160.0f, 160.0f) == Frame);
}

TEST_CASE("Progress bars fill the way they are told, as far as their percent says")
{
	const FWidgetRect Rect{NullEntity, glm::vec2(100.0f, 50.0f), glm::vec2(200.0f, 40.0f)};
	FProgressBarComponent Bar;
	Bar.Percent = 0.25f;
	struct FCase
	{
		EProgressBarFillType Type;
		glm::vec2 Min;
		glm::vec2 Size;
		glm::vec4 UV;
	};
	const FCase Cases[] = {
		{EProgressBarFillType::LeftToRight, {100.0f, 50.0f}, {50.0f, 40.0f}, {0.0f, 0.0f, 0.25f, 1.0f}},
		{EProgressBarFillType::RightToLeft, {250.0f, 50.0f}, {50.0f, 40.0f}, {0.75f, 0.0f, 1.0f, 1.0f}},
		{EProgressBarFillType::TopToBottom, {100.0f, 50.0f}, {200.0f, 10.0f}, {0.0f, 0.0f, 1.0f, 0.25f}},
		{EProgressBarFillType::BottomToTop, {100.0f, 80.0f}, {200.0f, 10.0f}, {0.0f, 0.75f, 1.0f, 1.0f}},
		{EProgressBarFillType::FillFromCenter, {175.0f, 65.0f}, {50.0f, 10.0f}, {0.375f, 0.375f, 0.625f, 0.625f}},
		{EProgressBarFillType::FillFromCenterHorizontal, {175.0f, 50.0f}, {50.0f, 40.0f}, {0.375f, 0.0f, 0.625f, 1.0f}},
		{EProgressBarFillType::FillFromCenterVertical, {100.0f, 65.0f}, {200.0f, 10.0f}, {0.0f, 0.375f, 1.0f, 0.625f}},
	};
	for (const FCase& Case : Cases)
	{
		CAPTURE(static_cast<int32>(Case.Type));
		Bar.BarFillType = Case.Type;
		const FProgressBarFill Fill = GetProgressBarFill(Bar, Rect, 1.0f);
		CHECK(Fill.Min == Case.Min);
		CHECK(Fill.Size == Case.Size);
		CHECK(glm::vec4(Fill.MinUV, Fill.MaxUV) == Case.UV);

		// Full is all of it, whichever way it got there.
		FProgressBarComponent Full = Bar;
		Full.Percent = 1.0f;
		const FProgressBarFill All = GetProgressBarFill(Full, Rect, 1.0f);
		CHECK(All.Min == Rect.Min);
		CHECK(All.Size == Rect.Size);
	}
}

TEST_CASE("Progress bars are never more than full or less than empty, and keep their border")
{
	const FWidgetRect Rect{NullEntity, glm::vec2(100.0f, 50.0f), glm::vec2(200.0f, 40.0f)};
	FProgressBarComponent Bar;
	const auto GetWidth = [&Bar, &Rect](float Percent)
	{
		Bar.Percent = Percent;
		return GetProgressBarFill(Bar, Rect, 1.0f).Size.x;
	};
	CHECK(GetWidth(0.0f) == 0.0f);
	CHECK(GetWidth(-3.0f) == 0.0f);
	CHECK(GetWidth(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
	CHECK(GetWidth(1.5f) == 200.0f);
	CHECK(GetWidth(std::numeric_limits<float>::infinity()) == 200.0f);

	// The border scales with the screen, in whole pixels: 3 of 2 x 1.25 and 8 of 6 x 1.25.
	Bar.Percent = 0.5f;
	Bar.BorderPadding = glm::vec2(6.0f, 2.0f);
	const FProgressBarFill Fill = GetProgressBarFill(Bar, Rect, 1.25f);
	CHECK(Fill.Min == glm::vec2(108.0f, 53.0f));
	CHECK(Fill.Size == glm::vec2(92.0f, 34.0f));
	// One wider than the bar leaves nothing, and there are none that stick out.
	Bar.BorderPadding = glm::vec2(500.0f);
	CHECK(GetProgressBarFill(Bar, Rect, 1.0f).Size == glm::vec2(0.0f));
	Bar.BorderPadding = glm::vec2(-10.0f);
	CHECK(GetProgressBarFill(Bar, Rect, 1.0f).Min == Rect.Min);
}

TEST_CASE("A scene has a user interface once it has a widget, visible or not")
{
	FScene Scene;
	CHECK_FALSE(HasWidgets(Scene));
	const FEntity Widget = AddWidget(Scene, FWidgetComponent{});
	Scene.GetRegistry().GetComponent<FWidgetComponent>(Widget).bVisible = false;
	CHECK(HasWidgets(Scene));
	Scene.DestroyEntity(Widget);
	CHECK_FALSE(HasWidgets(Scene));
}
