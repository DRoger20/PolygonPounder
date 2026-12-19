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

	/// <summary>
	/// Pauses the game from the next frame on, or lets it play on: physics, OnUpdate and OnFixedUpdate, game time and
	/// the sounds in the world wait. What goes on is the user interface with its buttons' events, OnPausedUpdate of
	/// every script, sounds of Audio.PlayOneShot and audio sources with PlayWhenPaused. Setting it does nothing, after
	/// the engine logs a warning, when nothing runs the game to pause it.
	/// </summary>
	public static unsafe bool IsPaused
	{
		get => Native.Api.GetPaused() == 1;
		set => Native.Api.SetPaused(value ? 1 : 0);
	}
}
