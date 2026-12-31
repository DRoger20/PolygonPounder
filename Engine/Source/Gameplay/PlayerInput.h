#pragma once

#include "Core/CoreTypes.h"
#include "Platform/Input.h"

#include <string>
#include <string_view>
#include <vector>

struct FProjectInput;

/**
 * A key, a mouse button or a movement of the mouse, or a button, stick or trigger of a gamepad, as input mappings name
 * them: "Space", "LeftMouseButton", "MouseX", "Gamepad_FaceButton_Bottom", "Gamepad_LeftX".
 */
struct FKey
{
	enum class EKind : uint8
	{
		None,
		Keyboard,
		MouseButton,
		MouseX,
		MouseY,
		MouseWheel,
		GamepadButton,
		GamepadAxis,
	};

	FKey() = default;
	constexpr FKey(EKey InKey) : Kind(InKey != EKey::Unknown ? EKind::Keyboard : EKind::None), Key(InKey) {}
	constexpr FKey(EMouseButton InButton) : Kind(EKind::MouseButton), Button(InButton) {}
	constexpr FKey(EGamepadButton InButton) : Kind(EKind::GamepadButton), GamepadButton(InButton) {}
	constexpr FKey(EGamepadAxis InAxis) : Kind(EKind::GamepadAxis), GamepadAxis(InAxis) {}

	static constexpr FKey MouseX() { return FKey(EKind::MouseX); }
	static constexpr FKey MouseY() { return FKey(EKind::MouseY); }
	static constexpr FKey MouseWheelAxis() { return FKey(EKind::MouseWheel); }

	/**
	 * The key of a name: a key of the keyboard as Platform/Input.h names them ("A", "Space", "LeftShift"),
	 * "LeftMouseButton", "RightMouseButton", "MiddleMouseButton", "MouseX", "MouseY" or "MouseWheelAxis", or one of
	 * Unreal's names for what is on a gamepad:
	 *
	 *     Gamepad_FaceButton_Bottom (A or cross), _Right (B or circle), _Left (X or square), _Top (Y or triangle)
	 *     Gamepad_LeftShoulder, Gamepad_RightShoulder, Gamepad_LeftTrigger, Gamepad_RightTrigger
	 *     Gamepad_Special_Left (View or Create), Gamepad_Special_Right (Menu or Options)
	 *     Gamepad_LeftThumbstick, Gamepad_RightThumbstick: the sticks as buttons, pressed down
	 *     Gamepad_DPad_Up, _Down, _Left, _Right
	 *     Gamepad_LeftX, Gamepad_LeftY, Gamepad_RightX, Gamepad_RightY: the sticks, right and up being positive
	 *     Gamepad_LeftTriggerAxis, Gamepad_RightTriggerAxis: how far the triggers are pulled
	 *
	 * An invalid key for anything else.
	 */
	static FKey FromName(std::string_view Name);
	/** The name that FromName knows it by, or "None" for an invalid key. */
	std::string GetName() const;

	/** Every key there is: the keyboard's, then the mouse's and the gamepad's. */
	static std::vector<FKey> GetAll();

	bool IsValid() const { return Kind != EKind::None; }
	/** A movement of the mouse, a stick or a trigger, which has a value rather than being down or up. */
	bool IsAxis() const
	{
		return Kind == EKind::MouseX || Kind == EKind::MouseY || Kind == EKind::MouseWheel ||
			   Kind == EKind::GamepadAxis;
	}
	bool IsGamepadKey() const { return Kind == EKind::GamepadButton || Kind == EKind::GamepadAxis; }

	bool IsDown(const FInputState& Input) const;
	bool WasPressed(const FInputState& Input) const;
	bool WasReleased(const FInputState& Input) const;
	/**
	 * 1 while a key or button is down, else 0. For the mouse, how far it moved in the frame: in pixels for MouseX
	 * (right is positive) and MouseY (up is positive), in steps of the wheel for MouseWheelAxis (away is positive). For
	 * a stick or trigger, where it is: from -1 or 0 to 1, for as long as it is held there. What turns with it has to
	 * take the time into account, as APawn::AddControllerYawRate does, where the mouse's movement is one already.
	 */
	float GetValue(const FInputState& Input) const;

	bool operator==(const FKey&) const = default;

	EKind Kind = EKind::None;
	EKey Key = EKey::Unknown;
	EMouseButton Button = EMouseButton::Left;
	EGamepadButton GamepadButton = EGamepadButton::FaceBottom;
	EGamepadAxis GamepadAxis = EGamepadAxis::LeftX;

private:
	constexpr explicit FKey(EKind InKind) : Kind(InKind) {}
};

/**
 * The names gameplay code binds input to, and the keys behind them: Unreal's action and axis mappings. A world gets
 * them from the project (Project.json's Input), and code can add more.
 */
class FPlayerInput
{
public:
	/**
	 * Adds a project's mappings. Keys without a known name are left out, and named in OutWarnings, unless they are
	 * "None": a mapping whose key is still to be chosen.
	 */
	void AddMappings(const FProjectInput& Mappings, std::vector<std::string>& OutWarnings);
	/** Lets a key set off an action. Nothing happens if it does already. */
	void AddActionMapping(std::string_view Action, FKey Key);
	/** Lets a key move an axis by Scale; one of the mouse or a gamepad moves it by its value times Scale. */
	void AddAxisMapping(std::string_view Axis, FKey Key, float Scale = 1.0f);

	bool HasAction(std::string_view Action) const;
	bool HasAxis(std::string_view Axis) const;

	/** One of the action's keys went down in this frame. */
	bool WasActionPressed(const FInputState& Input, std::string_view Action) const;
	/** One of the action's keys went up in this frame. */
	bool WasActionReleased(const FInputState& Input, std::string_view Action) const;
	bool IsActionDown(const FInputState& Input, std::string_view Action) const;
	/** The sum of what the axis's keys give, each times its scale. */
	float GetAxisValue(const FInputState& Input, std::string_view Axis) const;

private:
	struct FActionMapping
	{
		std::string Action;
		FKey Key;
	};

	struct FAxisMapping
	{
		std::string Axis;
		FKey Key;
		float Scale = 1.0f;
	};

	std::vector<FActionMapping> Actions;
	std::vector<FAxisMapping> Axes;
};
