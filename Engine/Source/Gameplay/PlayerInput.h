#pragma once

#include "Core/CoreTypes.h"
#include "Platform/Input.h"

#include <string>
#include <string_view>
#include <vector>

struct FProjectInput;

/** A key, a mouse button or a movement of the mouse, as input mappings name them: "Space", "LeftMouseButton", "MouseX".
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
	};

	FKey() = default;
	FKey(EKey InKey) : Kind(InKey != EKey::Unknown ? EKind::Keyboard : EKind::None), Key(InKey) {}
	FKey(EMouseButton InButton) : Kind(EKind::MouseButton), Button(InButton) {}

	static FKey MouseX() { return FKey(EKind::MouseX); }
	static FKey MouseY() { return FKey(EKind::MouseY); }
	static FKey MouseWheelAxis() { return FKey(EKind::MouseWheel); }

	/**
	 * The key of a name: a key of the keyboard as Platform/Input.h names them ("A", "Space", "LeftShift"),
	 * "LeftMouseButton", "RightMouseButton", "MiddleMouseButton", "MouseX", "MouseY" or "MouseWheelAxis". An invalid
	 * key for anything else.
	 */
	static FKey FromName(std::string_view Name);
	std::string GetName() const;

	bool IsValid() const { return Kind != EKind::None; }
	/** A movement of the mouse, which has a value rather than being down or up. */
	bool IsAxis() const { return Kind == EKind::MouseX || Kind == EKind::MouseY || Kind == EKind::MouseWheel; }

	bool IsDown(const FInputState& Input) const;
	bool WasPressed(const FInputState& Input) const;
	bool WasReleased(const FInputState& Input) const;
	/**
	 * 1 while a key or button is down, else 0. For the mouse, how far it moved in the frame: in pixels for MouseX
	 * (right is positive) and MouseY (up is positive), in steps of the wheel for MouseWheelAxis (away is positive).
	 */
	float GetValue(const FInputState& Input) const;

	bool operator==(const FKey&) const = default;

	EKind Kind = EKind::None;
	EKey Key = EKey::Unknown;
	EMouseButton Button = EMouseButton::Left;

private:
	explicit FKey(EKind InKind) : Kind(InKind) {}
};

/**
 * The names gameplay code binds input to, and the keys behind them: Unreal's action and axis mappings. A world gets
 * them from the project (Project.json's Input), and code can add more.
 */
class FPlayerInput
{
public:
	/** Adds a project's mappings. Keys without a known name are left out, and named in OutWarnings. */
	void AddMappings(const FProjectInput& Mappings, std::vector<std::string>& OutWarnings);
	/** Lets a key set off an action. Nothing happens if it does already. */
	void AddActionMapping(std::string_view Action, FKey Key);
	/** Lets a key move an axis by Scale; a mouse axis moves it by how far the mouse moved, times Scale. */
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
