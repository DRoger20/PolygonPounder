using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>The game as a whole.</summary>
public static class Application
{
	/// <summary>
	/// Ends the game once the current frame is done: an exported game closes, and the editor stops playing. Returns
	/// false, after the engine logs a warning, when nothing runs the game to end it.
	/// </summary>
	public static unsafe bool Quit() => Native.Api.RequestQuit() == 1;
}
