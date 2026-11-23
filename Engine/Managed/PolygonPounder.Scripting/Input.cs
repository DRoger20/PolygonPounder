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
/// Keyboard and mouse state for the current frame. "Pressed" and "released" are true only in the frame the change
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

	private static Vector2 ReadMouse(int pair)
	{
		double* state = stackalloc double[6];
		Native.Api.GetMouseState(state);
		return new Vector2((float)state[pair * 2], (float)state[pair * 2 + 1]);
	}
}
