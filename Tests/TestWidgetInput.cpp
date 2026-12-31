#include "Core/Components.h"
#include "Core/WidgetInput.h"

#include <doctest/doctest.h>

#include <initializer_list>
#include <string>
#include <vector>

namespace
{
/** A screen where a widget unit is a pixel, with a mouse. */
struct FButtonFixture
{
	FScene Scene;
	FWidgetInput Input;
	FWidgetPointer Pointer;
	FWidgetKeys Keys;

	FButtonFixture() { Pointer.ScreenSize = glm::vec2(1920.0f, 1080.0f); }

	FEntity AddWidget(const char* Name, const glm::vec2& Position, const glm::vec2& Size, FEntity Parent = NullEntity)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		FWidgetComponent Widget;
		Widget.Position = Position;
		Widget.Size = Size;
		Scene.GetRegistry().AddComponent<FWidgetComponent>(Entity, Widget);
		if (!Parent.IsNull())
		{
			REQUIRE(Scene.SetParent(Entity, Parent));
		}
		return Entity;
	}

	/** 100 x 100, with its top left at X, 0. */
	FEntity AddButton(const char* Name, float X)
	{
		const FEntity Entity = AddWidget(Name, glm::vec2(X, 0.0f), glm::vec2(100.0f));
		Scene.GetRegistry().AddComponent<FButtonComponent>(Entity);
		return Entity;
	}

	/** A column of buttons with 20 between them, the first of which has the default focus: a menu. */
	std::vector<FEntity> AddMenu(std::initializer_list<const char*> Names)
	{
		std::vector<FEntity> Buttons;
		for (const char* Name : Names)
		{
			const FEntity Button = AddWidget(
				Name, glm::vec2(500.0f, 120.0f * static_cast<float>(Buttons.size())), glm::vec2(200.0f, 100.0f));
			Scene.GetRegistry().AddComponent<FButtonComponent>(Button).bDefaultFocus = Buttons.empty();
			Buttons.push_back(Button);
		}
		return Buttons;
	}

	/** Puts a button at a place in the world, its top left corner there. */
	void MoveIntoWorld(FEntity Button, const glm::vec3& Position)
	{
		FWidgetComponent& Widget = Scene.GetRegistry().GetComponent<FWidgetComponent>(Button);
		Widget.Space = EWidgetSpace::World;
		Widget.Position = glm::vec2(0.0f);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Button).Position = Position;
	}

	FButtonComponent& GetButton(FEntity Entity) { return Scene.GetRegistry().GetComponent<FButtonComponent>(Entity); }

	/** A frame with the mouse at a place, its button down or up. Returns what happened: "Play Hovered, Play Pressed".
	 */
	std::string Frame(std::optional<glm::vec2> Position, bool bDown = false)
	{
		Pointer.Position = Position;
		Pointer.bPressed = bDown && !Pointer.bDown;
		Pointer.bReleased = !bDown && Pointer.bDown;
		Pointer.bDown = bDown;
		return Update();
	}

	/** A frame in which a key goes in a direction, with the mouse where it was. */
	std::string Go(const glm::ivec2& Direction)
	{
		Keys.Direction = Direction;
		const std::string Happened = Frame(Pointer.Position);
		Keys.Direction = glm::ivec2(0);
		return Happened;
	}

	/** A frame in which the key that presses the chosen button is down or up. */
	std::string PressKey(bool bDown)
	{
		Keys.bPressed = bDown && !Keys.bDown;
		Keys.bReleased = !bDown && Keys.bDown;
		Keys.bDown = bDown;
		const std::string Happened = Frame(Pointer.Position);
		Keys.bPressed = false;
		Keys.bReleased = false;
		return Happened;
	}

	std::string Update()
	{
		Input.Update(Scene, Pointer, Keys);
		std::string Happened;
		for (const FButtonEvent& Event : Input.GetEvents())
		{
			constexpr const char* Names[] = {"Hovered", "Unhovered", "Pressed", "Released", "Clicked"};
			Happened += (Happened.empty() ? "" : ", ") +
						Scene.GetRegistry().GetComponent<FNameComponent>(Event.Button).Name + " " +
						Names[static_cast<size_t>(Event.Type)];
		}
		return Happened;
	}
};

const glm::vec2 OnPlay(50.0f, 50.0f);
const glm::vec2 OnQuit(250.0f, 50.0f);
const glm::vec2 Beside(150.0f, 50.0f);

const glm::ivec2 GoUp(0, -1);
const glm::ivec2 GoDown(0, 1);
const glm::ivec2 GoLeft(-1, 0);
const glm::ivec2 GoRight(1, 0);
} // namespace

TEST_CASE("A button is hovered, pressed, released and clicked, and shows it")
{
	FButtonFixture Fixture;
	const FEntity Play = Fixture.AddButton("Play", 0.0f);
	Fixture.AddButton("Quit", 200.0f);
	CHECK(Fixture.Frame(Beside).empty());
	CHECK(Fixture.Frame(OnPlay) == "Play Hovered");
	CHECK(Fixture.GetButton(Play).State == EButtonState::Hovered);
	CHECK(Fixture.Frame(OnPlay).empty());
	CHECK(Fixture.Frame(OnPlay, true) == "Play Pressed");
	CHECK(Fixture.GetButton(Play).State == EButtonState::Pressed);
	CHECK(Fixture.Frame(OnPlay, true).empty());
	CHECK(Fixture.Frame(OnPlay) == "Play Released, Play Clicked");
	CHECK(Fixture.GetButton(Play).State == EButtonState::Hovered);
	CHECK(Fixture.Frame(OnQuit) == "Play Unhovered, Quit Hovered");
	CHECK(Fixture.GetButton(Play).State == EButtonState::Normal);
	// The cursor is gone, as when the game captures the mouse.
	CHECK(Fixture.Frame(std::nullopt) == "Quit Unhovered");
	CHECK(Fixture.Input.GetUpdateCount() == 8);
}

TEST_CASE("Letting go of a button elsewhere does not click it, and pressing elsewhere presses none")
{
	FButtonFixture Fixture;
	const FEntity Play = Fixture.AddButton("Play", 0.0f);
	const FEntity Quit = Fixture.AddButton("Quit", 200.0f);
	Fixture.Frame(OnPlay);
	Fixture.Frame(OnPlay, true);
	CHECK(Fixture.Frame(Beside, true) == "Play Unhovered");
	CHECK(Fixture.GetButton(Play).State == EButtonState::Normal);
	// Other buttons do not light up meanwhile.
	CHECK(Fixture.Frame(OnQuit, true) == "Quit Hovered");
	CHECK(Fixture.GetButton(Quit).State == EButtonState::Normal);
	CHECK(Fixture.Frame(OnQuit) == "Play Released");

	// Back on it in time, it is clicked.
	Fixture.Frame(OnPlay);
	Fixture.Frame(OnPlay, true);
	Fixture.Frame(Beside, true);
	CHECK(Fixture.Frame(OnPlay, true) == "Play Hovered");
	CHECK(Fixture.Frame(OnPlay) == "Play Released, Play Clicked");

	Fixture.Frame(Beside);
	CHECK(Fixture.Frame(Beside, true).empty());
	CHECK(Fixture.Frame(OnPlay, true) == "Play Hovered");
	CHECK(Fixture.Frame(OnPlay).empty());
}

TEST_CASE("A click within one frame is a click")
{
	FButtonFixture Fixture;
	Fixture.AddButton("Play", 0.0f);
	Fixture.Pointer.Position = OnPlay;
	Fixture.Pointer.bPressed = true;
	Fixture.Pointer.bReleased = true;
	CHECK(Fixture.Update() == "Play Hovered, Play Pressed, Play Released, Play Clicked");
	CHECK(Fixture.Input.HasPress());
	// Up and down again in one, at the end of a longer press.
	Fixture.Pointer = {Fixture.Pointer.ScreenSize, OnPlay, true, true, false};
	CHECK(Fixture.Update() == "Play Pressed");
	Fixture.Pointer.bReleased = true;
	CHECK(Fixture.Update() == "Play Released, Play Clicked, Play Pressed");
}

TEST_CASE("The widgets in a button belong to it, and what covers it keeps the mouse off")
{
	FButtonFixture Fixture;
	const FEntity Play = Fixture.AddButton("Play", 0.0f);
	// A text that reaches out of the button.
	const FEntity Label = Fixture.AddWidget("Label", glm::vec2(0.0f), glm::vec2(180.0f, 100.0f), Play);
	Fixture.Scene.GetRegistry().AddComponent<FTextBlockComponent>(Label).Text = "Play";
	CHECK(Fixture.Frame(Beside) == "Play Hovered");

	const FEntity Cover = Fixture.AddWidget("Cover", glm::vec2(0.0f), glm::vec2(300.0f, 300.0f));
	CHECK(Fixture.Frame(Beside).empty());
	Fixture.Scene.GetRegistry().AddComponent<FImageComponent>(Cover);
	CHECK(Fixture.Frame(Beside) == "Play Unhovered");
	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Cover).bVisible = false;
	CHECK(Fixture.Frame(Beside) == "Play Hovered");
	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Play).bVisible = false;
	CHECK(Fixture.Frame(Beside) == "Play Unhovered");
}

TEST_CASE("Nothing happens to a button that is not enabled, but it takes the mouse")
{
	FButtonFixture Fixture;
	const FEntity Play = Fixture.AddButton("Play", 0.0f);
	Fixture.GetButton(Play).bEnabled = false;
	CHECK(Fixture.Frame(OnPlay).empty());
	CHECK(Fixture.Frame(OnPlay, true).empty());
	CHECK(Fixture.Input.HasPress());
	CHECK(Fixture.Frame(OnPlay).empty());

	// Disabled, gone or hidden while it is held down, it is let go of without a click.
	Fixture.GetButton(Play).bEnabled = true;
	Fixture.Frame(OnPlay);
	CHECK(Fixture.Frame(OnPlay, true) == "Play Pressed");
	Fixture.GetButton(Play).bEnabled = false;
	CHECK(Fixture.Frame(OnPlay, true) == "Play Unhovered, Play Released");
	CHECK(Fixture.Frame(OnPlay).empty());

	Fixture.GetButton(Play).bEnabled = true;
	Fixture.Frame(OnPlay);
	Fixture.Frame(OnPlay, true);
	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Play).bVisible = false;
	CHECK(Fixture.Frame(OnPlay, true) == "Play Unhovered");
	CHECK(Fixture.Frame(OnPlay) == "Play Released");

	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Play).bVisible = true;
	Fixture.Frame(OnPlay);
	Fixture.Frame(OnPlay, true);
	Fixture.Scene.DestroyEntity(Play);
	CHECK(Fixture.Frame(OnPlay, true).empty());
	CHECK(Fixture.Frame(OnPlay).empty());
}

TEST_CASE("The interface has the mouse button from when it goes down on a button until it is up")
{
	FButtonFixture Fixture;
	Fixture.AddButton("Play", 0.0f);
	Fixture.Frame(OnPlay);
	CHECK_FALSE(Fixture.Input.HasPress());
	Fixture.Frame(OnPlay, true);
	CHECK(Fixture.Input.HasPress());
	Fixture.Frame(Beside, true);
	CHECK(Fixture.Input.HasPress());
	// The frame it comes up in too, or the game would see a release without a press.
	Fixture.Frame(Beside);
	CHECK(Fixture.Input.HasPress());
	Fixture.Frame(Beside);
	CHECK_FALSE(Fixture.Input.HasPress());

	// What went down beside it stays the game's.
	Fixture.Frame(Beside, true);
	Fixture.Frame(OnPlay, true);
	CHECK_FALSE(Fixture.Input.HasPress());
	Fixture.Frame(OnPlay);
	CHECK_FALSE(Fixture.Input.HasPress());
}

TEST_CASE("The lost mouse lets go of what it held")
{
	FButtonFixture Fixture;
	Fixture.AddButton("Play", 0.0f);
	Fixture.Frame(OnPlay);
	Fixture.Frame(OnPlay, true);
	CHECK(Fixture.Frame(std::nullopt, true) == "Play Unhovered");
	// Up, without anyone having seen it go up.
	Fixture.Pointer.bDown = false;
	Fixture.Pointer.bReleased = false;
	Fixture.Pointer.Position = OnPlay;
	CHECK(Fixture.Update() == "Play Hovered, Play Released");
}

TEST_CASE("A button in the world is where the game's camera sees its entity, under those on the screen")
{
	FButtonFixture Fixture;
	const FEntity Door = Fixture.AddButton("Door", 0.0f);
	Fixture.MoveIntoWorld(Door, glm::vec3(0.0f));
	const glm::vec2 Middle = Fixture.Pointer.ScreenSize * 0.5f + glm::vec2(50.0f);
	// Nothing sees it yet.
	CHECK(Fixture.Frame(Middle).empty());
	const FEntity Camera = Fixture.Scene.CreateEntity("Camera");
	Fixture.Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position.z = 5.0f;
	CHECK(Fixture.Frame(Middle) == "Door Hovered");
	CHECK(Fixture.Frame(Middle, true) == "Door Pressed");
	CHECK(Fixture.Frame(Middle) == "Door Released, Door Clicked");

	// The camera turns away, and it leaves the cursor.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position.x = 3.0f;
	CHECK(Fixture.Frame(Middle) == "Door Unhovered");
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position.x = 0.0f;
	const FEntity Menu = Fixture.AddButton("Menu", 960.0f);
	Fixture.Scene.GetRegistry().GetComponent<FWidgetComponent>(Menu).Position.y = 540.0f;
	CHECK(Fixture.Frame(Middle) == "Menu Hovered");
}

TEST_CASE("Keys choose a menu's buttons, beginning with the one that has the default focus, and press them")
{
	FButtonFixture Fixture;
	const std::vector<FEntity> Menu = Fixture.AddMenu({"Play", "Options", "Quit"});
	CHECK(Fixture.Update() == "Play Hovered");
	CHECK(Fixture.Input.HasKeys());
	CHECK(Fixture.GetButton(Menu[0]).State == EButtonState::Hovered);
	CHECK(Fixture.Go(GoDown) == "Play Unhovered, Options Hovered");
	CHECK(Fixture.Go(GoDown) == "Options Unhovered, Quit Hovered");
	// There is nothing below, and nothing beside them.
	CHECK(Fixture.Go(GoDown).empty());
	CHECK(Fixture.Go(GoLeft).empty());
	CHECK(Fixture.Go(GoRight).empty());
	CHECK(Fixture.Go(GoUp) == "Quit Unhovered, Options Hovered");

	CHECK(Fixture.PressKey(true) == "Options Pressed");
	CHECK(Fixture.GetButton(Menu[1]).State == EButtonState::Pressed);
	// One that is held down is not left.
	CHECK(Fixture.Go(GoDown).empty());
	CHECK(Fixture.PressKey(false) == "Options Released, Options Clicked");
	CHECK(Fixture.GetButton(Menu[1]).State == EButtonState::Hovered);
	// The mouse button is still the game's.
	CHECK_FALSE(Fixture.Input.HasPress());

	// Down and up in one frame, and one that is let go of as it goes away.
	Fixture.Keys.bPressed = true;
	Fixture.Keys.bReleased = true;
	CHECK(Fixture.Update() == "Options Pressed, Options Released, Options Clicked");
	Fixture.Keys = {};
	CHECK(Fixture.PressKey(true) == "Options Pressed");
	Fixture.GetButton(Menu[1]).bEnabled = false;
	CHECK(Fixture.PressKey(true) == "Options Unhovered, Play Hovered, Options Released");
	CHECK(Fixture.PressKey(false).empty());
}

TEST_CASE("Without a button that has the default focus on the screen, the keys are the game's")
{
	FButtonFixture Fixture;
	const FEntity Pause = Fixture.AddButton("Pause", 0.0f);
	CHECK(Fixture.Update().empty());
	CHECK_FALSE(Fixture.Input.HasKeys());
	CHECK(Fixture.Go(GoDown).empty());
	CHECK(Fixture.PressKey(true).empty());
	CHECK(Fixture.PressKey(false).empty());

	// A menu that opens has them until it closes.
	const std::vector<FEntity> Menu = Fixture.AddMenu({"Resume", "Quit"});
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.GetComponent<FWidgetComponent>(Menu[0]).bVisible = false;
	CHECK(Fixture.Update().empty());
	CHECK_FALSE(Fixture.Input.HasKeys());
	Registry.GetComponent<FWidgetComponent>(Menu[0]).bVisible = true;
	CHECK(Fixture.Update() == "Resume Hovered");
	CHECK(Fixture.Input.HasKeys());
	CHECK(Fixture.Go(GoDown) == "Resume Unhovered, Quit Hovered");
	Registry.GetComponent<FWidgetComponent>(Menu[0]).bVisible = false;
	CHECK(Fixture.Update() == "Quit Unhovered");
	CHECK_FALSE(Fixture.Input.HasKeys());
	// The next time, it begins anew.
	Registry.GetComponent<FWidgetComponent>(Menu[0]).bVisible = true;
	CHECK(Fixture.Update() == "Resume Hovered");

	// Outside of the screen it is not open either, nor without a screen.
	Registry.GetComponent<FWidgetComponent>(Menu[0]).Position.x = -500.0f;
	CHECK(Fixture.Update() == "Resume Unhovered");
	CHECK_FALSE(Fixture.Input.HasKeys());
	Registry.GetComponent<FWidgetComponent>(Menu[0]).Position.x = 500.0f;
	Fixture.Pointer.ScreenSize = glm::vec2(0.0f);
	CHECK(Fixture.Update().empty());
	CHECK_FALSE(Fixture.Input.HasKeys());
	CHECK(Fixture.GetButton(Pause).State == EButtonState::Normal);
}

TEST_CASE("Buttons that cannot be pressed are passed over, and choosing begins at the nearest that can")
{
	FButtonFixture Fixture;
	const std::vector<FEntity> Menu = Fixture.AddMenu({"Continue", "New", "Options", "Quit"});
	Fixture.GetButton(Menu[0]).bEnabled = false;
	Fixture.GetButton(Menu[2]).bEnabled = false;
	CHECK(Fixture.Update() == "New Hovered");
	CHECK(Fixture.Go(GoDown) == "New Unhovered, Quit Hovered");
	CHECK(Fixture.Go(GoUp) == "Quit Unhovered, New Hovered");
	CHECK(Fixture.Go(GoUp).empty());

	// Of several with the default focus, the first that can be pressed.
	FButtonFixture Other;
	const std::vector<FEntity> Buttons = Other.AddMenu({"Continue", "New", "Options"});
	Other.GetButton(Buttons[0]).bEnabled = false;
	Other.GetButton(Buttons[2]).bDefaultFocus = true;
	CHECK(Other.Update() == "Options Hovered");

	// With nothing to press, there is nothing to choose.
	for (const FEntity Button : Buttons)
	{
		Other.GetButton(Button).bEnabled = false;
	}
	CHECK(Other.Update() == "Options Unhovered");
	CHECK_FALSE(Other.Input.HasKeys());
}

TEST_CASE("Keys go to the nearest button in their direction, and rather to one that is on the way than beside it")
{
	FButtonFixture Fixture;
	// Two columns of two, and a wide one below.
	const auto Add = [&Fixture](const char* Name, float X, float Y, float Width)
	{
		const FEntity Button = Fixture.AddWidget(Name, glm::vec2(X, Y), glm::vec2(Width, 50.0f));
		Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Button);
		return Button;
	};
	const FEntity First = Add("A", 0.0f, 0.0f, 100.0f);
	Add("B", 300.0f, 0.0f, 100.0f);
	Add("C", 0.0f, 100.0f, 100.0f);
	Add("D", 300.0f, 100.0f, 100.0f);
	Add("Wide", 0.0f, 200.0f, 400.0f);
	Fixture.GetButton(First).bDefaultFocus = true;
	CHECK(Fixture.Update() == "A Hovered");
	CHECK(Fixture.Go(GoRight) == "A Unhovered, B Hovered");
	CHECK(Fixture.Go(GoDown) == "B Unhovered, D Hovered");
	CHECK(Fixture.Go(GoLeft) == "D Unhovered, C Hovered");
	CHECK(Fixture.Go(GoDown) == "C Unhovered, Wide Hovered");
	// It reaches as far as they do, so nothing is beside it.
	CHECK(Fixture.Go(GoRight).empty());
	CHECK(Fixture.Go(GoLeft).empty());
	CHECK(Fixture.Go(GoUp) == "Wide Unhovered, C Hovered");
	CHECK(Fixture.Go(GoUp) == "C Unhovered, A Hovered");
	CHECK(Fixture.Go(GoUp).empty());
	// What is not straight ahead can be reached too, when nothing else is.
	const FEntity Corner = Add("Corner", 1500.0f, 900.0f, 100.0f);
	CHECK(Fixture.Go(GoRight) == "A Unhovered, B Hovered");
	CHECK(Fixture.Go(GoRight) == "B Unhovered, Corner Hovered");
	Fixture.Scene.DestroyEntity(Corner);
	CHECK(Fixture.Update() == "A Hovered");
}

TEST_CASE("Keys stay in a dialog that covers the menu, and begin with its own default")
{
	FButtonFixture Fixture;
	Fixture.AddMenu({"Play", "Quit"});
	CHECK(Fixture.Update() == "Play Hovered");
	CHECK(Fixture.Go(GoDown) == "Play Unhovered, Quit Hovered");
	const FEntity Dialog = Fixture.AddWidget("Dialog", glm::vec2(0.0f), glm::vec2(1920.0f, 1080.0f));
	Fixture.Scene.GetRegistry().AddComponent<FImageComponent>(Dialog).Color = glm::vec4(0.0f, 0.0f, 0.0f, 0.5f);
	const FEntity Yes = Fixture.AddWidget("Yes", glm::vec2(700.0f, 900.0f), glm::vec2(100.0f), Dialog);
	const FEntity No = Fixture.AddWidget("No", glm::vec2(900.0f, 900.0f), glm::vec2(100.0f), Dialog);
	Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(Yes);
	Fixture.Scene.GetRegistry().AddComponent<FButtonComponent>(No).bDefaultFocus = true;
	// Its text belongs to a button, and does not cover it.
	const FEntity Text = Fixture.AddWidget("Text", glm::vec2(0.0f), glm::vec2(100.0f), No);
	Fixture.Scene.GetRegistry().AddComponent<FTextBlockComponent>(Text).Text = "No";
	CHECK(Fixture.Update() == "Quit Unhovered, No Hovered");
	CHECK(Fixture.Go(GoUp).empty());
	CHECK(Fixture.Go(GoLeft) == "No Unhovered, Yes Hovered");
	Fixture.Scene.DestroyEntity(Dialog);
	CHECK(Fixture.Update() == "Play Hovered");
}

TEST_CASE("The mouse takes the buttons when it moves or presses, and the keys go on from where it was")
{
	FButtonFixture Fixture;
	const std::vector<FEntity> Menu = Fixture.AddMenu({"Play", "Options", "Quit"});
	const glm::vec2 OnOptions(600.0f, 170.0f);
	const glm::vec2 OnQuitButton(600.0f, 290.0f);
	const glm::vec2 Nowhere(1500.0f, 800.0f);
	// A cursor that lies on a button, or is nudged there, has not chosen it.
	CHECK(Fixture.Frame(OnOptions) == "Play Hovered");
	CHECK(Fixture.Frame(OnOptions + glm::vec2(3.0f, 0.0f)).empty());
	CHECK(Fixture.Frame(OnOptions + glm::vec2(20.0f, 0.0f)) == "Play Unhovered, Options Hovered");

	// The keys go on from there, and the cursor stays where it is without a say.
	CHECK(Fixture.Go(GoDown) == "Options Unhovered, Quit Hovered");
	CHECK(Fixture.Update().empty());
	CHECK(Fixture.PressKey(true) == "Quit Pressed");
	// Not even when it moves: one press at a time.
	CHECK(Fixture.Frame(OnOptions).empty());
	CHECK(Fixture.Frame(OnOptions, true).empty());
	CHECK(Fixture.Frame(OnOptions).empty());
	CHECK(Fixture.PressKey(false) == "Quit Released, Quit Clicked");
	CHECK(Fixture.Frame(Nowhere) == "Quit Unhovered");

	// The first key only shows where it is, or a press would be a guess.
	CHECK(Fixture.PressKey(true) == "Quit Hovered");
	CHECK(Fixture.PressKey(false).empty());
	CHECK(Fixture.PressKey(true) == "Quit Pressed");
	CHECK(Fixture.PressKey(false) == "Quit Released, Quit Clicked");
	// That is the one that the mouse was on last, if it was.
	CHECK(Fixture.Frame(OnOptions) == "Quit Unhovered, Options Hovered");
	CHECK(Fixture.Frame(Nowhere) == "Options Unhovered");
	CHECK(Fixture.Go(GoUp) == "Options Hovered");
	CHECK(Fixture.Go(GoUp) == "Options Unhovered, Play Hovered");

	// A click where the cursor lies counts at once, and the keys cannot take the button from it.
	Fixture.Frame(OnQuitButton);
	Fixture.Go(GoUp);
	CHECK(Fixture.GetButton(Menu[1]).State == EButtonState::Hovered);
	CHECK(Fixture.Frame(OnQuitButton, true) == "Options Unhovered, Quit Hovered, Quit Pressed");
	Fixture.Keys.Direction = GoUp;
	Fixture.Keys.bPressed = true;
	CHECK(Fixture.Frame(OnQuitButton, true).empty());
	Fixture.Keys = {};
	CHECK(Fixture.Frame(OnQuitButton) == "Quit Released, Quit Clicked");

	// The cursor goes, as when a game captures the mouse, and comes back somewhere else without being moved.
	CHECK(Fixture.Frame(std::nullopt).empty());
	CHECK(Fixture.GetButton(Menu[2]).State == EButtonState::Hovered);
	CHECK(Fixture.Frame(OnOptions).empty());
}
