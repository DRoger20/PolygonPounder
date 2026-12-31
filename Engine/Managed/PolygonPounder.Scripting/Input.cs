using System.Numerics;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>Keyboard keys. The order matches the engine's EKey; never reorder.</summary>
public enum Key
{
#pragma warning disable CS1591 // The names are self explanatory.
	Unknown,
	A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
	Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
	F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
	Space, Escape, Enter, Tab, Backspace, Delete,
	Left, Right, Up, Down,
	LeftShift, RightShift, LeftControl, RightControl, LeftAlt, RightAlt,
#pragma warning restore CS1591
}

/// <summary>Mouse buttons. The order matches the engine's EMouseButton.</summary>
public enum MouseButton
{
	/// <summary>Primary button.</summary>
	Left,
	/// <summary>Secondary button.</summary>
	Right,
	/// <summary>Wheel button.</summary>
	Middle,
}

/// <summary>
/// The buttons of a gamepad, by where they are, since what is on them differs. The order matches the engine's
/// EGamepadButton.
/// </summary>
public enum GamepadButton
{
	/// <summary>A on an Xbox gamepad, the cross on a PlayStation one.</summary>
	FaceBottom,
	/// <summary>B or the circle.</summary>
	FaceRight,
	/// <summary>X or the square.</summary>
	FaceLeft,
	/// <summary>Y or the triangle.</summary>
	FaceTop,
	/// <summary>The upper button on the left shoulder.</summary>
	LeftShoulder,
	/// <summary>The upper button on the right shoulder.</summary>
	RightShoulder,
	/// <summary>The left trigger, which is down once it is pulled some way.</summary>
	LeftTrigger,
	/// <summary>The right trigger, which is down once it is pulled some way.</summary>
	RightTrigger,
	/// <summary>View or Create, left of the middle.</summary>
	SpecialLeft,
	/// <summary>Menu or Options, right of the middle.</summary>
	SpecialRight,
	/// <summary>The left stick, pressed like a button.</summary>
	LeftThumbstick,
	/// <summary>The right stick, pressed like a button.</summary>
	RightThumbstick,
	/// <summary>Up on the directional pad.</summary>
	DPadUp,
	/// <summary>Down on the directional pad.</summary>
	DPadDown,
	/// <summary>Left on the directional pad.</summary>
	DPadLeft,
	/// <summary>Right on the directional pad.</summary>
	DPadRight,
}

/// <summary>What moves on a gamepad. The order matches the engine's EGamepadAxis.</summary>
public enum GamepadAxis
{
	/// <summary>The left stick, from -1 (left) to 1 (right).</summary>
	LeftX,
	/// <summary>The left stick, from -1 (down) to 1 (up).</summary>
	LeftY,
	/// <summary>The right stick, from -1 (left) to 1 (right).</summary>
	RightX,
	/// <summary>The right stick, from -1 (down) to 1 (up).</summary>
	RightY,
	/// <summary>The left trigger, from 0 to 1 when it is pulled all the way.</summary>
	LeftTrigger,
	/// <summary>The right trigger, from 0 to 1 when it is pulled all the way.</summary>
	RightTrigger,
}

/// <summary>
/// Keyboard, mouse and gamepad for the current frame. "Pressed" and "released" are true only in the frame the change
/// happened. Everything reads as released when the game runs without input (headless).
/// </summary>
public static unsafe class Input
{
	private const int Down = 0;
	private const int Pressed = 1;
	private const int Released = 2;

	/// <summary>True while the key is held.</summary>
	public static bool IsKeyDown(Key key) => Native.Api.GetKeyState((int)key, Down) != 0;

	/// <summary>True in the frame the key went down.</summary>
	public static bool WasKeyPressed(Key key) => Native.Api.GetKeyState((int)key, Pressed) != 0;

	/// <summary>True in the frame the key went up.</summary>
	public static bool WasKeyReleased(Key key) => Native.Api.GetKeyState((int)key, Released) != 0;

	/// <summary>True while the button is held.</summary>
	public static bool IsMouseButtonDown(MouseButton button) => Native.Api.GetMouseButtonState((int)button, Down) != 0;

	/// <summary>True in the frame the button went down.</summary>
	public static bool WasMouseButtonPressed(MouseButton button) =>
		Native.Api.GetMouseButtonState((int)button, Pressed) != 0;

	/// <summary>True in the frame the button went up.</summary>
	public static bool WasMouseButtonReleased(MouseButton button) =>
		Native.Api.GetMouseButtonState((int)button, Released) != 0;

	/// <summary>Cursor position in window pixels, origin top left.</summary>
	public static Vector2 MousePosition => ReadMouse(0);

	/// <summary>Cursor movement this frame, in pixels.</summary>
	public static Vector2 MouseDelta => ReadMouse(1);

	/// <summary>Scroll wheel movement this frame.</summary>
	public static Vector2 Scroll => ReadMouse(2);

	/// <summary>
	/// Whether the game has the mouse to itself: the cursor is hidden and held in the window, so that the mouse can turn
	/// the view without end (<see cref="MouseDelta"/>). Set it when play begins, and to false while a menu is open. Each
	/// scene begins without. In the editor, Shift+F1 frees the mouse and a click in the viewport captures it again.
	/// Setting it does nothing, after the engine logs a warning, when nothing runs the game to capture the mouse.
	/// </summary>
	public static bool IsMouseCaptured
	{
		get => Native.Api.GetMouseCaptured() != 0;
		set => Native.Api.SetMouseCaptured(value ? 1 : 0);
	}

	/// <summary>Whether a gamepad is connected. Several play as one.</summary>
	public static bool IsGamepadConnected => Native.Api.GetGamepadState(0) != 0;

	/// <summary>
	/// Whether the player used a gamepad last, rather than the keyboard and mouse: which buttons to tell them to press.
	/// </summary>
	public static bool IsUsingGamepad => Native.Api.GetGamepadState(1) != 0;

	/// <summary>True while the gamepad's button is held.</summary>
	public static bool IsGamepadButtonDown(GamepadButton button) =>
		Native.Api.GetGamepadButtonState((int)button, Down) != 0;

	/// <summary>True in the frame the gamepad's button went down.</summary>
	public static bool WasGamepadButtonPressed(GamepadButton button) =>
		Native.Api.GetGamepadButtonState((int)button, Pressed) != 0;

	/// <summary>True in the frame the gamepad's button went up.</summary>
	public static bool WasGamepadButtonReleased(GamepadButton button) =>
		Native.Api.GetGamepadButtonState((int)button, Released) != 0;

	/// <summary>
	/// Where a stick or trigger is, for as long as it is held there: what it turns or moves by has to be multiplied with
	/// <see cref="Time.DeltaTime"/>. Exactly 0 near its rest.
	/// </summary>
	public static float GetGamepadAxis(GamepadAxis axis) => Native.Api.GetGamepadAxis((int)axis);

	/// <summary>The left stick, no longer than 1: right and up are positive.</summary>
	public static Vector2 LeftStick => new(GetGamepadAxis(GamepadAxis.LeftX), GetGamepadAxis(GamepadAxis.LeftY));

	/// <summary>The right stick, no longer than 1: right and up are positive.</summary>
	public static Vector2 RightStick => new(GetGamepadAxis(GamepadAxis.RightX), GetGamepadAxis(GamepadAxis.RightY));

	private static Vector2 ReadMouse(int pair)
	{
		double* state = stackalloc double[6];
		Native.Api.GetMouseState(state);
		return new Vector2((float)state[pair * 2], (float)state[pair * 2 + 1]);
	}
}
