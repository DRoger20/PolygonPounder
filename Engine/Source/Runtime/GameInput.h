#pragma once

#include "Core/System.h"
#include "Core/WidgetInput.h"
#include "Platform/Input.h"

#include <glm/vec2.hpp>

#include <array>

/**
 * Gives a play session its input: the mouse to the buttons of the user interface (FWidgetInput) while the game has not
 * captured it, a gamepad and the arrow keys to those of a menu that wants them (FButtonComponent::bDefaultFocus), and
 * to the game's code everything but what these took, so that a click does not fire a gun too. Add it before the systems
 * that run the game's code.
 */
class FGameInputSystem final : public FSystem
{
public:
	/** Source is the player's input, and Loop the loop the system is in. Both must outlive it. */
	FGameInputSystem(const FInputState& InSource, const FEngineLoop& InLoop);

	void OnBeginFrame(FScene& Scene) override;

	/** The frame's input, for the game's code. */
	const FInputState& GetInput() const { return Input; }
	/** What the player does to the buttons, for those who pass it on to the game's code. */
	const FWidgetInput& GetWidgetInput() const { return WidgetInput; }

	/** What chooses and presses the buttons of a menu, besides the left stick. */
	static constexpr std::array MenuKeys{EKey::Up, EKey::Down, EKey::Left, EKey::Right, EKey::Enter, EKey::Space};
	static constexpr std::array MenuButtons{EGamepadButton::DPadUp,
											EGamepadButton::DPadDown,
											EGamepadButton::DPadLeft,
											EGamepadButton::DPadRight,
											EGamepadButton::FaceBottom};

private:
	FWidgetPointer ReadPointer() const;
	FWidgetKeys ReadKeys();
	/** The direction the left stick has just been pushed in, with down positive, or none. */
	glm::ivec2 ReadStick();
	/** Takes what is the menu's out of the game's input, where Previous is that of the last frame. */
	void TakeMenuInput(const FInputState& Previous);

	const FInputState& Source;
	const FEngineLoop& Loop;
	FInputState Input;
	FWidgetInput WidgetInput;
	/** Where the stick is held, once that has been read. */
	glm::ivec2 StickDirection{0};
	/** Those that went to a menu, until they are let go of: the press that closes it is not the game's either. */
	std::array<bool, MenuKeys.size()> TakenKeys{};
	std::array<bool, MenuButtons.size()> TakenButtons{};
};
