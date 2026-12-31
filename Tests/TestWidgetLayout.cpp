#include "Core/Components.h"
#include "Core/WidgetLayout.h"

#include <doctest/doctest.h>

#include <array>
#include <limits>
#include <span>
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

TEST_CASE("A scene has something to show without a camera once it has a widget on the screen, visible or not")
{
	FScene Scene;
	CHECK_FALSE(HasScreenWidgets(Scene));
	const FEntity Widget = AddWidget(Scene, FWidgetComponent{});
	Scene.GetRegistry().GetComponent<FWidgetComponent>(Widget).bVisible = false;
	CHECK(HasScreenWidgets(Scene));

	// One in the world is nowhere without a camera, and nor is what it holds.
	const FEntity Inner = AddWidget(Scene, FWidgetComponent{}, Widget);
	Scene.GetRegistry().GetComponent<FWidgetComponent>(Widget).Space = EWidgetSpace::World;
	CHECK_FALSE(HasScreenWidgets(Scene));
	REQUIRE(Scene.SetParent(Inner, NullEntity));
	CHECK(HasScreenWidgets(Scene));
	Scene.DestroyEntity(Inner);
	Scene.DestroyEntity(Widget);
	CHECK_FALSE(HasScreenWidgets(Scene));
}

namespace
{
/** A camera 10 m in front of the origin that sees 10 m up and down there, so that 54 pixels of Screen are a metre. */
struct FWorldWidgetFixture
{
	FWorldWidgetFixture()
	{
		Camera = Scene.CreateEntity("Camera");
		GetPosition(Camera) = glm::vec3(0.0f, 0.0f, 10.0f);
		Scene.GetRegistry().AddComponent<FCameraComponent>(Camera).FovYDegrees = 90.0f;
	}

	glm::vec3& GetPosition(FEntity Entity)
	{
		return Scene.GetRegistry().GetComponent<FTransformComponent>(Entity).Position;
	}

	FWidgetComponent& GetWidget(FEntity Entity) { return Scene.GetRegistry().GetComponent<FWidgetComponent>(Entity); }

	/** A widget in the world of 100 x 20, the middle of its bottom edge at Position. */
	FEntity AddTag(const glm::vec3& Position, FEntity Parent = NullEntity)
	{
		FWidgetComponent Widget;
		Widget.Space = EWidgetSpace::World;
		Widget.Size = glm::vec2(100.0f, 20.0f);
		Widget.Alignment = glm::vec2(0.5f, 1.0f);
		const FEntity Entity = AddWidget(Scene, Widget, Parent);
		GetPosition(Entity) = Position;
		return Entity;
	}

	std::vector<FWidgetRect> Layout() const { return LayoutWidgets(Scene, Screen); }

	FScene Scene;
	FEntity Camera;
};
} // namespace

TEST_CASE("Widgets in the world hang from where their entity is on the screen, as large as ever")
{
	FWorldWidgetFixture Fixture;
	const FEntity Character = Fixture.Scene.CreateEntity("Character");
	const FEntity Tag = Fixture.AddTag(glm::vec3(0.0f, 2.0f, 0.0f), Character);
	// 2 m up from the middle of the screen, and 5 m to the right once its character walks there.
	CheckRect(Fixture.Layout().at(0), glm::vec2(910.0f, 412.0f), glm::vec2(100.0f, 20.0f));
	Fixture.GetPosition(Character).x = 5.0f;
	CheckRect(Fixture.Layout().at(0), glm::vec2(1180.0f, 412.0f), glm::vec2(100.0f, 20.0f));
	// Twice as far away it moves half as much, and keeps its size.
	Fixture.GetPosition(Character).z = -10.0f;
	CheckRect(Fixture.Layout().at(0), glm::vec2(1045.0f, 466.0f), glm::vec2(100.0f, 20.0f));

	// There is nothing to be anchored to or to stretch with: Position, in widget units, and Alignment place it.
	FWidgetComponent& Widget = Fixture.GetWidget(Tag);
	Widget.AnchorMax = glm::vec2(1.0f);
	Widget.Position = glm::vec2(10.0f, -6.0f);
	CheckRect(Fixture.Layout().at(0), glm::vec2(1055.0f, 460.0f), glm::vec2(100.0f, 20.0f));
	Widget.Alignment = glm::vec2(0.0f);
	const std::vector<FWidgetRect> Small = LayoutWidgets(Fixture.Scene, Screen * 0.5f);
	CheckRect(Small.at(0), glm::vec2(553.0f, 240.0f), glm::vec2(50.0f, 10.0f));

	// Always on a whole pixel, where its character is between two.
	Fixture.GetPosition(Character) = glm::vec3(0.01f, 0.013f, 0.0f);
	Widget.Position = glm::vec2(0.0f);
	const FWidgetRect Rect = Fixture.Layout().at(0);
	CHECK(Rect.Min == glm::round(Rect.Min));
}

TEST_CASE("Widgets below one in the world are laid out in it, and those in the world wherever they are themselves")
{
	FWorldWidgetFixture Fixture;
	const FEntity Tag = Fixture.AddTag(glm::vec3(0.0f));
	const FEntity Bar = AddWidget(
		Fixture.Scene, MakeWidget(glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 4.0f), glm::vec2(100.0f, 8.0f)), Tag);
	// Their transforms mean nothing.
	Fixture.GetPosition(Bar) = glm::vec3(3.0f);
	const FEntity Other = Fixture.AddTag(glm::vec3(0.0f, 1.0f, 0.0f), Tag);
	const FEntity Panel = AddWidget(Fixture.Scene, MakeWidget(glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(10.0f)));
	const FEntity InPanel = Fixture.AddTag(glm::vec3(0.0f, -1.0f, 0.0f), Panel);

	const std::vector<FWidgetRect> Layout = Fixture.Layout();
	// Those on the screen are over all that are in the world, whatever they are below.
	CHECK(GetOrder(Layout) == std::vector<FEntity>{Tag, Bar, Other, InPanel, Panel});
	CheckRect(Layout.at(0), glm::vec2(910.0f, 520.0f), glm::vec2(100.0f, 20.0f));
	CheckRect(Layout.at(1), glm::vec2(910.0f, 544.0f), glm::vec2(100.0f, 8.0f));
	CheckRect(Layout.at(2), glm::vec2(910.0f, 466.0f), glm::vec2(100.0f, 20.0f));
	CheckRect(Layout.at(3), glm::vec2(910.0f, 574.0f), glm::vec2(100.0f, 20.0f));

	// Hiding one hides those below it, in the world too.
	Fixture.GetWidget(Tag).bVisible = false;
	CHECK(GetOrder(Fixture.Layout()) == std::vector<FEntity>{InPanel, Panel});
	Fixture.GetWidget(Panel).bVisible = false;
	CHECK(Fixture.Layout().empty());
}

TEST_CASE("Widgets in the world are drawn from far to near, with how deep they are")
{
	FWorldWidgetFixture Fixture;
	const FEntity Near = Fixture.AddTag(glm::vec3(0.0f, 0.0f, 5.0f));
	const FEntity Far = Fixture.AddTag(glm::vec3(0.0f, 0.0f, -20.0f));
	const FEntity Middle = Fixture.AddTag(glm::vec3(0.0f));
	const FEntity Beside = Fixture.AddTag(glm::vec3(1.0f, 0.0f, 0.0f));
	const FEntity Below = AddWidget(Fixture.Scene, FWidgetComponent{}, Far);
	const std::vector<FWidgetRect> Layout = Fixture.Layout();
	REQUIRE(GetOrder(Layout) == std::vector<FEntity>{Far, Below, Middle, Beside, Near});
	CHECK(Layout[0].Depth > Layout[2].Depth);
	CHECK(Layout[1].Depth == Layout[0].Depth);
	CHECK(Layout[3].Depth == doctest::Approx(Layout[2].Depth));
	CHECK(Layout[2].Depth > Layout[4].Depth);
	CHECK(Layout[4].Depth > 0.0f);
	CHECK(Layout[0].Depth < 1.0f);

	// What shows through everything, and what is on the screen, has no depth.
	Fixture.GetWidget(Far).bHideBehindObjects = false;
	AddWidget(Fixture.Scene, FWidgetComponent{});
	const std::vector<FWidgetRect> Through = Fixture.Layout();
	CHECK(Through.at(0).Entity == Far);
	CHECK(Through.at(0).Depth == 0.0f);
	CHECK(Through.at(1).Depth == 0.0f);
	CHECK(Through.back().Depth == 0.0f);
}

TEST_CASE("Widgets in the world are left out where the camera does not see their entity, or from too far")
{
	FWorldWidgetFixture Fixture;
	const FEntity Tag = Fixture.AddTag(glm::vec3(0.0f));
	const auto IsShown = [&Fixture](float Z)
	{
		Fixture.GetPosition(Fixture.Scene.FindEntityByName("Widget")).z = Z;
		return !Fixture.Layout().empty();
	};
	CHECK(IsShown(0.0f));
	// Behind the camera, at it, nearer than its near plane and farther than its far plane.
	CHECK_FALSE(IsShown(20.0f));
	CHECK_FALSE(IsShown(10.0f));
	CHECK_FALSE(IsShown(9.95f));
	CHECK(IsShown(9.85f));
	CHECK(IsShown(-980.0f));
	CHECK_FALSE(IsShown(-995.0f));
	CHECK_FALSE(IsShown(std::numeric_limits<float>::quiet_NaN()));
	CHECK_FALSE(IsShown(std::numeric_limits<float>::infinity()));

	Fixture.GetWidget(Tag).MaxDrawDistance = 12.0f;
	CHECK(IsShown(-1.9f));
	CHECK_FALSE(IsShown(-2.1f));
	Fixture.GetWidget(Tag).MaxDrawDistance = 0.0f;
	CHECK(IsShown(0.0f));

	// Another view than the scene's camera has, from the other side: what was on the left is on the right.
	Fixture.GetPosition(Tag) = glm::vec3(-5.0f, 0.0f, 0.0f);
	FCameraView Behind;
	Behind.Camera.FovYDegrees = 90.0f;
	Behind.CameraToWorld = glm::mat4(glm::vec4(-1.0f, 0.0f, 0.0f, 0.0f),
									 glm::vec4(0.0f, 1.0f, 0.0f, 0.0f),
									 glm::vec4(0.0f, 0.0f, -1.0f, 0.0f),
									 glm::vec4(0.0f, 0.0f, -10.0f, 1.0f));
	CheckRect(Fixture.Layout().at(0), glm::vec2(640.0f, 520.0f), glm::vec2(100.0f, 20.0f));
	CheckRect(
		LayoutWidgets(Fixture.Scene, Screen, &Behind).at(0), glm::vec2(1180.0f, 520.0f), glm::vec2(100.0f, 20.0f));

	// A screen without any size, and a scene without a camera, show none of them.
	CHECK(LayoutWidgets(Fixture.Scene, glm::vec2(0.0f)).empty());
	CHECK(LayoutWidgets(Fixture.Scene, glm::vec2(0.0f, 100.0f)).empty());
	AddWidget(Fixture.Scene, FWidgetComponent{});
	Fixture.Scene.DestroyEntity(Fixture.Camera);
	CHECK(Fixture.Layout().size() == 1);
	CHECK(LayoutWidgets(Fixture.Scene, Screen, &Behind).size() == 2);
}

TEST_CASE("Icons stand where they are in the view, facing it, the farthest first")
{
	const FWorldWidgetFixture Fixture;
	const FCameraView View = *Fixture.Scene.GetCameraView();
	// The camera is at Z = 10 and sees 90 degrees, so a metre is 540 pixels / the distance.
	std::array<FViewIcon, 3> Icons;
	Icons[0].Entity = FEntity{7, 1};
	Icons[1].Entity = FEntity{8, 1};
	Icons[1].Position = glm::vec3(4.0f, 2.0f, -10.0f);
	Icons[2].Entity = FEntity{9, 1};
	Icons[2].Position = glm::vec3(0.0f, 0.0f, 8.0f);
	const std::vector<FViewIconRect> Rects = LayoutIcons(Icons, Screen, View);
	REQUIRE(Rects.size() == 3);
	CHECK(Rects[0].Icon == &Icons[1]);
	CHECK(Rects[1].Icon == &Icons[0]);
	CHECK(Rects[2].Icon == &Icons[2]);
	CHECK(Rects[0].Rect.Entity == Icons[1].Entity);
	// Half a metre, 20 m away: 13.5 pixels around the point.
	CHECK(Rects[0].Rect.Size == glm::vec2(13.5f));
	CHECK(glm::distance(Rects[0].Rect.Min + Rects[0].Rect.Size * 0.5f, glm::vec2(960.0f + 108.0f, 540.0f - 54.0f)) <
		  1.0f);
	CHECK(Rects[1].Rect.Size == glm::vec2(27.0f));
	// Never larger than 40, so that it covers little of what is close.
	CHECK(Rects[2].Rect.Size == glm::vec2(40.0f));
	CheckRect(Rects[2].Rect, glm::vec2(940.0f, 520.0f), glm::vec2(40.0f));
	// As deep as their place, which is what hides them.
	CHECK(Rects[0].Rect.Depth > Rects[1].Rect.Depth);
	CHECK(Rects[1].Rect.Depth > Rects[2].Rect.Depth);
	CHECK(Rects[2].Rect.Depth > 0.0f);
	CHECK(Rects[0].Rect.Depth < 1.0f);
}

TEST_CASE("Icons are left out outside of the view, and from so far that they would be specks")
{
	const FWorldWidgetFixture Fixture;
	const FCameraView View = *Fixture.Scene.GetCameraView();
	const auto IsShown = [&View](const glm::vec3& Position, const glm::vec2& ScreenSize)
	{
		FViewIcon Icon;
		Icon.Position = Position;
		return !LayoutIcons(std::span(&Icon, 1), ScreenSize, View).empty();
	};
	CHECK(IsShown(glm::vec3(0.0f), Screen));
	// Behind the camera, at it, beyond 8 pixels (33 m), and nowhere.
	CHECK_FALSE(IsShown(glm::vec3(0.0f, 0.0f, 12.0f), Screen));
	CHECK_FALSE(IsShown(glm::vec3(0.0f, 0.0f, 10.0f), Screen));
	CHECK(IsShown(glm::vec3(0.0f, 0.0f, -23.0f), Screen));
	CHECK_FALSE(IsShown(glm::vec3(0.0f, 0.0f, -25.0f), Screen));
	CHECK_FALSE(IsShown(glm::vec3(std::numeric_limits<float>::quiet_NaN()), Screen));
	CHECK_FALSE(IsShown(glm::vec3(0.0f), glm::vec2(0.0f)));
	CHECK(LayoutIcons({}, Screen, View).empty());
}
