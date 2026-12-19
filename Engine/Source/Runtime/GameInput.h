#pragma once

#include "Core/System.h"
#include "Core/WidgetInput.h"
#include "Platform/Input.h"

/**
 * Gives a play session its input: the mouse to the buttons of the user interface (FWidgetInput) while the game has not
 * captured it, and everything to the game's code but the clicks on buttons, so that one does not fire a gun too. Add it
 * before the systems that run the game's code.
 */
class FGameInputSystem final : public FSystem
{
public:
	/** Source is the keyboard and mouse, and Loop the loop the system is in. Both must outlive it. */
	FGameInputSystem(const FInputState& InSource, const FEngineLoop& InLoop) : Source(InSource), Loop(InLoop) {}

	void OnBeginFrame(FScene& Scene) override;

	/** The frame's input, for the game's code. */
	const FInputState& GetInput() const { return Input; }
	/** What the mouse does to the buttons, for those who pass it on to the game's code. */
	const FWidgetInput& GetWidgetInput() const { return WidgetInput; }

private:
	const FInputState& Source;
	const FEngineLoop& Loop;
	FInputState Input;
	FWidgetInput WidgetInput;
};
