#include "Core/Project.h"
#include "Gameplay/InputComponent.h"
#include "Gameplay/PlayerInput.h"

#include <doctest/doctest.h>

#include <string>
#include <set>
#include <string>
#include <vector>

TEST_CASE("Keys are named as input mappings name them")
{
	CHECK(FKey::FromName("Space") == FKey(EKey::Space));
	CHECK(FKey::FromName("A") == FKey(EKey::A));
	CHECK(FKey::FromName("LeftMouseButton") == FKey(EMouseButton::Left));
	CHECK(FKey::FromName("RightMouseButton") == FKey(EMouseButton::Right));
	CHECK(FKey::FromName("MiddleMouseButton") == FKey(EMouseButton::Middle));
	CHECK(FKey::FromName("MouseX") == FKey::MouseX());
	CHECK(FKey::FromName("MouseY") == FKey::MouseY());
	CHECK(FKey::FromName("MouseWheelAxis") == FKey::MouseWheelAxis());
	CHECK_FALSE(FKey::FromName("Nokey").IsValid());
	CHECK_FALSE(FKey::FromName("").IsValid());
	CHECK_FALSE(FKey(EKey::Unknown).IsValid());
	for (const char* Name : {"Space", "LeftShift", "F5", "LeftMouseButton", "MouseX", "MouseY", "MouseWheelAxis"})
	{
		CHECK(FKey::FromName(Name).GetName() == Name);
	}
	CHECK(FKey().GetName() == "None");
	CHECK(FKey::MouseX().IsAxis());
	CHECK(FKey::MouseWheelAxis().IsAxis());
	CHECK_FALSE(FKey(EKey::W).IsAxis());
	CHECK_FALSE(FKey(EKey::W).IsGamepadKey());
}

TEST_CASE("What is on a gamepad has Unreal's names")
{
	CHECK(FKey::FromName("Gamepad_FaceButton_Bottom") == FKey(EGamepadButton::FaceBottom));
	CHECK(FKey::FromName("Gamepad_Special_Right") == FKey(EGamepadButton::SpecialRight));
	CHECK(FKey::FromName("Gamepad_DPad_Left") == FKey(EGamepadButton::DPadLeft));
	CHECK(FKey::FromName("Gamepad_RightY") == FKey(EGamepadAxis::RightY));
	// The same trigger, as a button and as a value.
	CHECK(FKey::FromName("Gamepad_LeftTrigger") == FKey(EGamepadButton::LeftTrigger));
	CHECK(FKey::FromName("Gamepad_LeftTriggerAxis") == FKey(EGamepadAxis::LeftTrigger));
	CHECK_FALSE(FKey::FromName("Gamepad_A").IsValid());
	CHECK_FALSE(FKey::FromName("FaceBottom").IsValid());
	CHECK(FKey(EGamepadAxis::LeftX).IsAxis());
	CHECK(FKey(EGamepadAxis::LeftX).IsGamepadKey());
	CHECK_FALSE(FKey(EGamepadButton::FaceTop).IsAxis());
	CHECK(FKey(EGamepadButton::FaceTop).IsGamepadKey());

	// Every one has a name, and no two the same.
	for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadButton::Count); ++Index)
	{
		const FKey Key(static_cast<EGamepadButton>(Index));
		CAPTURE(Key.GetName());
		CHECK(FKey::FromName(Key.GetName()) == Key);
	}
	for (uint8 Index = 0; Index < static_cast<uint8>(EGamepadAxis::Count); ++Index)
	{
		const FKey Key(static_cast<EGamepadAxis>(Index));
		CAPTURE(Key.GetName());
		CHECK(FKey::FromName(Key.GetName()) == Key);
	}
	CHECK(FKey(EGamepadButton::Count).GetName() == "None");
}

TEST_CASE("All keys are listed once, and each by the name it is found by")
{
	const std::vector<FKey> Keys = FKey::GetAll();
	std::set<std::string> Names;
	for (const FKey& Key : Keys)
	{
		CAPTURE(Key.GetName());
		CHECK(Key.IsValid());
		CHECK(FKey::FromName(Key.GetName()) == Key);
		CHECK(Names.insert(Key.GetName()).second);
	}
	for (const char* Name : {"A", "RightAlt", "MiddleMouseButton", "MouseWheelAxis", "Gamepad_DPad_Up"})
	{
		CHECK_MESSAGE(Names.contains(Name), Name);
	}
	CHECK(Keys.size() == static_cast<size_t>(EKey::Count) - 1 + 6 + static_cast<size_t>(EGamepadButton::Count) +
							 static_cast<size_t>(EGamepadAxis::Count));
}

TEST_CASE("A gamepad's buttons and sticks set off actions and move axes, beside the keyboard's")
{
	FProjectInput Project;
	Project.Actions = {{"Jump", "Space"}, {"Jump", "Gamepad_FaceButton_Bottom"}, {"Fire", "Gamepad_RightTrigger"}};
	Project.Axes = {{"MoveForward", "W", 1.0f},
					{"MoveForward", "Gamepad_LeftY", 1.0f},
					{"Throttle", "Gamepad_RightTriggerAxis", 2.0f}};
	FPlayerInput Mappings;
	std::vector<std::string> Warnings;
	Mappings.AddMappings(Project, Warnings);
	CHECK(Warnings.empty());

	FInputState Input;
	Input.SetGamepadButton(EGamepadButton::FaceBottom, true);
	Input.SetGamepadAxis(EGamepadAxis::LeftY, -0.5f);
	Input.SetGamepadAxis(EGamepadAxis::RightTrigger, 0.75f);
	CHECK(Mappings.WasActionPressed(Input, "Jump"));
	CHECK(Mappings.IsActionDown(Input, "Jump"));
	CHECK(Mappings.WasActionPressed(Input, "Fire"));
	CHECK(Mappings.GetAxisValue(Input, "MoveForward") == -0.5f);
	CHECK(Mappings.GetAxisValue(Input, "Throttle") == 1.5f);
	CHECK(FKey(EGamepadButton::FaceBottom).GetValue(Input) == 1.0f);
	// A stick has a value, and is neither down nor up.
	CHECK(FKey(EGamepadAxis::LeftY).GetValue(Input) == -0.5f);
	CHECK_FALSE(FKey(EGamepadAxis::LeftY).IsDown(Input));
	CHECK_FALSE(FKey(EGamepadAxis::LeftY).WasPressed(Input));
	CHECK_FALSE(FKey(EGamepadAxis::LeftY).WasReleased(Input));

	Input.BeginFrame();
	Input.SetGamepadButton(EGamepadButton::FaceBottom, false);
	CHECK(Mappings.WasActionReleased(Input, "Jump"));
	CHECK_FALSE(Mappings.IsActionDown(Input, "Jump"));
	CHECK(Mappings.IsActionDown(Input, "Fire"));
}

TEST_CASE("Keys say whether they are down, and how far the mouse moved")
{
	FInputState Input;
	Input.SetKey(EKey::W, true);
	Input.SetMouseButton(EMouseButton::Right, true);
	CHECK(FKey(EKey::W).IsDown(Input));
	CHECK(FKey(EKey::W).WasPressed(Input));
	CHECK(FKey(EKey::W).GetValue(Input) == 1.0f);
	CHECK(FKey(EKey::S).GetValue(Input) == 0.0f);
	CHECK(FKey(EMouseButton::Right).WasPressed(Input));
	CHECK_FALSE(FKey(EMouseButton::Left).IsDown(Input));
	CHECK_FALSE(FKey().IsDown(Input));
	CHECK_FALSE(FKey::MouseX().IsDown(Input));

	Input.SetCursorPosition({10.0, 10.0});
	Input.SetCursorPosition({14.0, 7.0});
	Input.AddScroll({0.0, -2.0});
	CHECK(FKey::MouseX().GetValue(Input) == 4.0f);
	// Up is positive, though the window's y grows downwards.
	CHECK(FKey::MouseY().GetValue(Input) == 3.0f);
	CHECK(FKey::MouseWheelAxis().GetValue(Input) == -2.0f);

	Input.BeginFrame();
	Input.SetKey(EKey::W, false);
	CHECK(FKey(EKey::W).WasReleased(Input));
	CHECK(FKey(EMouseButton::Right).IsDown(Input));
	CHECK_FALSE(FKey(EMouseButton::Right).WasPressed(Input));
	CHECK(FKey::MouseX().GetValue(Input) == 0.0f);
}

TEST_CASE("Action and axis mappings add up their keys")
{
	FProjectInput Project;
	Project.Actions = {{"Jump", "Space"}, {"Jump", "Gamepad"}, {"Fire", "LeftMouseButton"}};
	Project.Axes = {{"MoveForward", "W", 1.0f}, {"MoveForward", "S", -1.0f}, {"Turn", "MouseX", 0.5f}};
	FPlayerInput Mappings;
	std::vector<std::string> Warnings;
	Mappings.AddMappings(Project, Warnings);
	CHECK(Warnings == std::vector<std::string>{"The input Jump has a key called 'Gamepad', and there is none"});
	CHECK(Mappings.HasAction("Jump"));
	CHECK(Mappings.HasAction("Fire"));
	CHECK_FALSE(Mappings.HasAction("MoveForward"));
	CHECK(Mappings.HasAxis("MoveForward"));
	CHECK_FALSE(Mappings.HasAxis("Jump"));

	FInputState Input;
	CHECK(Mappings.GetAxisValue(Input, "MoveForward") == 0.0f);
	Input.SetKey(EKey::W, true);
	Input.SetKey(EKey::Space, true);
	CHECK(Mappings.GetAxisValue(Input, "MoveForward") == 1.0f);
	CHECK(Mappings.WasActionPressed(Input, "Jump"));
	CHECK(Mappings.IsActionDown(Input, "Jump"));
	CHECK_FALSE(Mappings.WasActionPressed(Input, "Fire"));
	Input.SetKey(EKey::S, true);
	CHECK(Mappings.GetAxisValue(Input, "MoveForward") == 0.0f);
	Input.SetCursorPosition({0.0, 0.0});
	Input.SetCursorPosition({8.0, 0.0});
	CHECK(Mappings.GetAxisValue(Input, "Turn") == 4.0f);
	CHECK(Mappings.GetAxisValue(Input, "Nothing") == 0.0f);

	Input.BeginFrame();
	Input.SetKey(EKey::Space, false);
	CHECK(Mappings.WasActionReleased(Input, "Jump"));
	CHECK_FALSE(Mappings.IsActionDown(Input, "Jump"));

	// Code adds mappings of its own; the same key twice counts once for an action.
	Mappings.AddActionMapping("Jump", EKey::Space);
	Mappings.AddActionMapping("Crouch", EKey::C);
	Mappings.AddAxisMapping("Strafe", FKey(), 1.0f);
	CHECK(Mappings.HasAction("Crouch"));
	CHECK_FALSE(Mappings.HasAxis("Strafe"));
}

TEST_CASE("Mappings whose key is still to be chosen do nothing, and are no mistake")
{
	FProjectInput Project;
	Project.Actions = {{"Jump", "None"}, {"Fire", "F"}};
	Project.Axes = {{"Turn", "None", 1.0f}};
	FPlayerInput Mappings;
	std::vector<std::string> Warnings;
	Mappings.AddMappings(Project, Warnings);
	CHECK(Warnings.empty());
	CHECK_FALSE(Mappings.HasAction("Jump"));
	CHECK(Mappings.HasAction("Fire"));
	CHECK_FALSE(Mappings.HasAxis("Turn"));
}

TEST_CASE("Input components call what is bound: actions and keys first, then every axis")
{
	FPlayerInput Mappings;
	Mappings.AddActionMapping("Jump", EKey::Space);
	Mappings.AddAxisMapping("MoveRight", EKey::D, 1.0f);
	Mappings.AddAxisMapping("MoveRight", EKey::A, -1.0f);
	UInputComponent Component;
	CHECK_FALSE(Component.HasBindings());
	std::vector<std::string> Calls;
	Component.BindAxis("MoveRight",
					   [&Calls](float Value)
					   { Calls.push_back("MoveRight " + std::to_string(static_cast<int>(Value))); });
	Component.BindAction("Jump", IE_Pressed, [&Calls]() { Calls.push_back("Jump"); });
	Component.BindAction("Jump", IE_Released, [&Calls]() { Calls.push_back("Land"); });
	Component.BindKey(EKey::Escape, IE_Pressed, [&Calls]() { Calls.push_back("Escape"); });
	CHECK(Component.HasBindings());

	FInputState Input;
	Component.ProcessInput(Input, Mappings);
	CHECK(Calls == std::vector<std::string>{"MoveRight 0"});

	Calls.clear();
	Input.SetKey(EKey::A, true);
	Input.SetKey(EKey::Space, true);
	Input.SetKey(EKey::Escape, true);
	Component.ProcessInput(Input, Mappings);
	CHECK(Calls == std::vector<std::string>{"Jump", "Escape", "MoveRight -1"});
	CHECK(Component.GetAxisValue("MoveRight") == -1.0f);
	CHECK(Component.GetAxisValue("Nothing") == 0.0f);

	Calls.clear();
	Input.BeginFrame();
	Input.SetKey(EKey::Space, false);
	Component.ProcessInput(Input, Mappings);
	CHECK(Calls == std::vector<std::string>{"Land", "MoveRight -1"});

	// A function may change the bindings: what happens in the frame was decided before.
	Calls.clear();
	Component.ClearBindings();
	Component.BindAction("Jump",
						 IE_Pressed,
						 [&Calls, &Component]()
						 {
							 Calls.push_back("Jump");
							 Component.ClearBindings();
						 });
	Component.BindAxis("MoveRight", [&Calls](float) { Calls.push_back("MoveRight"); });
	Input.BeginFrame();
	Input.SetKey(EKey::Space, true);
	Component.ProcessInput(Input, Mappings);
	CHECK(Calls == std::vector<std::string>{"Jump", "MoveRight"});
	CHECK_FALSE(Component.HasBindings());

	Component.BindAxis("MoveRight", [](float) {});
	Component.BindKey(EKey::Q, IE_Released, []() {});
	Component.ClearActionBindings();
	CHECK(Component.HasBindings());
	Component.ClearAxisBindings();
	CHECK_FALSE(Component.HasBindings());
}

TEST_CASE("Bindings skip the input of a paused game, unless they say otherwise, and owe the releases they missed")
{
	FPlayerInput Mappings;
	Mappings.AddActionMapping("Fire", EKey::Space);
	Mappings.AddAxisMapping("MoveRight", EKey::D, 1.0f);
	UInputComponent Component;
	std::vector<std::string> Calls;
	const auto Say = [&Calls](const char* What) { return [&Calls, What]() { Calls.push_back(What); }; };
	Component.BindAction("Fire", IE_Pressed, Say("Fire"));
	Component.BindAction("Fire", IE_Released, Say("StopFire"));
	Component.BindKey(EKey::Escape, IE_Pressed, Say("Menu")).bExecuteWhenPaused = true;
	Component.BindAxis("MoveRight", [&Calls](float) { Calls.push_back("Move"); });
	Component.BindAxis("MoveRight", [&Calls](float) { Calls.push_back("Scroll"); }).bExecuteWhenPaused = true;

	FInputState Input;
	enum class EFrame
	{
		Playing,
		Paused,
		Disabled
	};
	const auto Frame = [&](EFrame Kind)
	{
		Calls.clear();
		if (Kind == EFrame::Disabled)
		{
			Component.SkipInput(Input, Mappings);
		}
		else
		{
			Component.ProcessInput(Input, Mappings, Kind == EFrame::Paused);
		}
		Input.BeginFrame();
		return Calls;
	};
	using FCalls = std::vector<std::string>;
	Input.SetKey(EKey::D, true);
	Input.SetKey(EKey::Space, true);
	CHECK(Frame(EFrame::Playing) == FCalls{"Fire", "Move", "Scroll"});
	CHECK(Component.GetAxisValue("MoveRight") == 1.0f);

	// Space comes up while the game is paused: the gun hears of it once the game plays on, and once only.
	Input.SetKey(EKey::Space, false);
	Input.SetKey(EKey::Escape, true);
	CHECK(Frame(EFrame::Paused) == FCalls{"Menu", "Scroll"});
	CHECK(Component.GetAxisValue("MoveRight") == 0.0f);
	CHECK(Frame(EFrame::Paused) == FCalls{"Scroll"});
	CHECK(Frame(EFrame::Playing) == FCalls{"StopFire", "Move", "Scroll"});
	CHECK(Frame(EFrame::Playing) == FCalls{"Move", "Scroll"});

	// A press nobody heard of has no release to tell of either.
	Input.SetKey(EKey::Space, true);
	CHECK(Frame(EFrame::Paused) == FCalls{"Scroll"});
	Input.SetKey(EKey::Space, false);
	CHECK(Frame(EFrame::Paused) == FCalls{"Scroll"});
	CHECK(Frame(EFrame::Playing) == FCalls{"Move", "Scroll"});

	// The same with input that is for nobody here, and with a key that is pressed again before anybody listens.
	Input.SetKey(EKey::Space, true);
	CHECK(Frame(EFrame::Playing) == FCalls{"Fire", "Move", "Scroll"});
	Input.SetKey(EKey::Space, false);
	CHECK(Frame(EFrame::Disabled).empty());
	CHECK(Component.GetAxisValue("MoveRight") == 0.0f);
	Input.SetKey(EKey::Space, true);
	CHECK(Frame(EFrame::Disabled).empty());
	CHECK(Frame(EFrame::Playing) == FCalls{"StopFire", "Move", "Scroll"});
	Input.SetKey(EKey::Space, false);
	CHECK(Frame(EFrame::Playing) == FCalls{"StopFire", "Move", "Scroll"});
}
