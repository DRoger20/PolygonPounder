#include "Core/Components.h"
#include "Core/WidgetInput.h"

#include <doctest/doctest.h>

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

	std::string Update()
	{
		Input.Update(Scene, Pointer);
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
