#include "Core/Components.h"
#include "Core/Scene.h"
#include "Runtime/GameInput.h"

#include <doctest/doctest.h>

#include <string>

// What a game's code and its menus get of the keyboard, the mouse and the gamepad.

namespace
{
/** A loop's input system, and a menu of two buttons that opens and closes. */
struct FMenuFixture
{
	FScene Scene;
	FEngineLoop Loop;
	FInputState Source;
	FEntity Resume;
	FEntity Quit;
	FGameInputSystem System{Source, Loop};

	FMenuFixture()
	{
		Source.SetScreenSize(glm::dvec2(1920.0, 1080.0));
		Resume = AddButton("Resume", 0.0f);
		Quit = AddButton("Quit", 200.0f);
		Scene.GetRegistry().GetComponent<FButtonComponent>(Resume).bDefaultFocus = true;
		ShowMenu(false);
	}

	FEntity AddButton(const char* Name, float Y)
	{
		const FEntity Entity = Scene.CreateEntity(Name);
		FWidgetComponent Widget;
		Widget.Position = glm::vec2(0.0f, Y);
		Widget.Size = glm::vec2(100.0f);
		Scene.GetRegistry().AddComponent<FWidgetComponent>(Entity, Widget);
		Scene.GetRegistry().AddComponent<FButtonComponent>(Entity);
		return Entity;
	}

	void ShowMenu(bool bVisible)
	{
		for (const FEntity Button : {Resume, Quit})
		{
			Scene.GetRegistry().GetComponent<FWidgetComponent>(Button).bVisible = bVisible;
		}
	}

	/** Runs a frame with the input as it is, begins the next one, and returns what happened to the buttons. */
	std::string Frame()
	{
		System.OnBeginFrame(Scene);
		Source.BeginFrame();
		std::string Happened;
		for (const FButtonEvent& Event : System.GetWidgetInput().GetEvents())
		{
			constexpr const char* Names[] = {"Hovered", "Unhovered", "Pressed", "Released", "Clicked"};
			Happened += (Happened.empty() ? "" : ", ") +
						Scene.GetRegistry().GetComponent<FNameComponent>(Event.Button).Name + " " +
						Names[static_cast<size_t>(Event.Type)];
		}
		return Happened;
	}

	const FInputState& Game() const { return System.GetInput(); }
};
} // namespace

TEST_CASE("While no menu is open, the game has every key and the gamepad")
{
	FMenuFixture Fixture;
	Fixture.Source.SetKey(EKey::Space, true);
	Fixture.Source.SetKey(EKey::Up, true);
	Fixture.Source.SetGamepadButton(EGamepadButton::FaceBottom, true);
	Fixture.Source.SetGamepadAxis(EGamepadAxis::LeftY, 1.0f);
	CHECK(Fixture.Frame().empty());
	CHECK(Fixture.Game().WasKeyPressed(EKey::Space));
	CHECK(Fixture.Game().IsKeyDown(EKey::Up));
	CHECK(Fixture.Game().WasGamepadButtonPressed(EGamepadButton::FaceBottom));
	CHECK(Fixture.Game().GetGamepadAxis(EGamepadAxis::LeftY) == 1.0f);
	CHECK(Fixture.Game().IsUsingGamepad());
}

TEST_CASE("A menu is chosen from with the directional pad, the left stick and the arrow keys")
{
	FMenuFixture Fixture;
	FInputState& Source = Fixture.Source;
	Fixture.ShowMenu(true);
	CHECK(Fixture.Frame() == "Resume Hovered");
	Source.SetGamepadButton(EGamepadButton::DPadDown, true);
	CHECK(Fixture.Frame() == "Resume Unhovered, Quit Hovered");
	CHECK(Fixture.Frame().empty());
	Source.SetGamepadButton(EGamepadButton::DPadDown, false);
	Source.SetKey(EKey::Up, true);
	CHECK(Fixture.Frame() == "Quit Unhovered, Resume Hovered");
	Source.SetKey(EKey::Up, false);

	// The stick goes one button for each push, however unsteady it is, and down is negative on it.
	Source.SetGamepadAxis(EGamepadAxis::LeftY, -0.3f);
	CHECK(Fixture.Frame().empty());
	Source.SetGamepadAxis(EGamepadAxis::LeftY, -0.7f);
	CHECK(Fixture.Frame() == "Resume Unhovered, Quit Hovered");
	for (const float Value : {-1.0f, -0.65f, -0.4f, -0.7f})
	{
		Source.SetGamepadAxis(EGamepadAxis::LeftY, Value);
		CHECK(Fixture.Frame().empty());
	}
	Source.SetGamepadAxis(EGamepadAxis::LeftY, 1.0f);
	CHECK(Fixture.Frame() == "Quit Unhovered, Resume Hovered");

	for (const EKey Key : {EKey::Enter, EKey::Space})
	{
		Source.SetKey(Key, true);
		CHECK(Fixture.Frame() == "Resume Pressed");
		Source.SetKey(Key, false);
		CHECK(Fixture.Frame() == "Resume Released, Resume Clicked");
	}
	Source.SetGamepadButton(EGamepadButton::FaceBottom, true);
	CHECK(Fixture.Frame() == "Resume Pressed");
	Source.SetGamepadButton(EGamepadButton::FaceBottom, false);
	CHECK(Fixture.Frame() == "Resume Released, Resume Clicked");
	// A game that has captured the mouse can open a menu for a gamepad nevertheless.
	Fixture.Loop.SetWantsMouseCapture(true);
	Source.SetGamepadButton(EGamepadButton::DPadDown, true);
	CHECK(Fixture.Frame() == "Resume Unhovered, Quit Hovered");
}

TEST_CASE("What a menu takes comes up for the game as it opens, and is the game's again once it is let go of")
{
	FMenuFixture Fixture;
	FInputState& Source = Fixture.Source;
	Source.SetKey(EKey::Space, true);
	Source.SetKey(EKey::W, true);
	Source.SetGamepadButton(EGamepadButton::FaceBottom, true);
	Source.SetGamepadAxis(EGamepadAxis::LeftY, -1.0f);
	Source.SetGamepadAxis(EGamepadAxis::RightX, 0.5f);
	Fixture.Frame();
	CHECK(Fixture.Game().IsKeyDown(EKey::Space));

	// Held already, these choose and press nothing in the menu; other keys stay the game's.
	Fixture.ShowMenu(true);
	CHECK(Fixture.Frame() == "Resume Hovered");
	CHECK(Fixture.Game().WasKeyReleased(EKey::Space));
	CHECK_FALSE(Fixture.Game().IsKeyDown(EKey::Space));
	CHECK(Fixture.Game().WasGamepadButtonReleased(EGamepadButton::FaceBottom));
	CHECK(Fixture.Game().GetGamepadAxis(EGamepadAxis::LeftY) == 0.0f);
	CHECK(Fixture.Game().GetGamepadAxis(EGamepadAxis::RightX) == 0.5f);
	CHECK(Fixture.Game().IsKeyDown(EKey::W));
	CHECK(Fixture.Frame().empty());
	CHECK_FALSE(Fixture.Game().WasKeyReleased(EKey::Space));
	Source.SetKey(EKey::Space, false);
	CHECK(Fixture.Frame().empty());
	CHECK_FALSE(Fixture.Game().WasKeyReleased(EKey::Space));

	// The press that closes it does not make the player jump, not even as it comes up.
	Source.SetKey(EKey::Space, true);
	CHECK(Fixture.Frame() == "Resume Pressed");
	Fixture.ShowMenu(false);
	Fixture.Frame();
	CHECK_FALSE(Fixture.Game().IsKeyDown(EKey::Space));
	Source.SetKey(EKey::Space, false);
	Fixture.Frame();
	CHECK_FALSE(Fixture.Game().WasKeyReleased(EKey::Space));
	Source.SetKey(EKey::Space, true);
	Fixture.Frame();
	CHECK(Fixture.Game().WasKeyPressed(EKey::Space));

	// One that goes down in the very frame after it closed is the game's.
	Fixture.ShowMenu(true);
	Fixture.Frame();
	Fixture.ShowMenu(false);
	Source.SetKey(EKey::Enter, true);
	Fixture.Frame();
	CHECK(Fixture.Game().WasKeyPressed(EKey::Enter));
}

TEST_CASE("A stick that is held as a scene begins chooses nothing until it is pushed again")
{
	FMenuFixture Before;
	Before.Source.SetGamepadAxis(EGamepadAxis::LeftY, -1.0f);
	Before.ShowMenu(true);
	FGameInputSystem Next(Before.Source, Before.Loop);
	Next.OnBeginFrame(Before.Scene);
	const FRegistry& Registry = Before.Scene.GetRegistry();
	CHECK(Registry.GetComponent<FButtonComponent>(Before.Resume).State == EButtonState::Hovered);
	Before.Source.SetGamepadAxis(EGamepadAxis::LeftY, 0.0f);
	Next.OnBeginFrame(Before.Scene);
	Before.Source.SetGamepadAxis(EGamepadAxis::LeftY, -1.0f);
	Next.OnBeginFrame(Before.Scene);
	CHECK(Registry.GetComponent<FButtonComponent>(Before.Quit).State == EButtonState::Hovered);
}
