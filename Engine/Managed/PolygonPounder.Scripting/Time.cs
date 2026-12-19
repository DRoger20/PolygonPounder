namespace PolygonPounder;

/// <summary>Frame timing, updated by the engine before scripts run.</summary>
public static class Time
{
	/// <summary>Seconds since the previous frame.</summary>
	public static float DeltaTime { get; internal set; }

	/// <summary>Seconds per fixed physics step.</summary>
	public static float FixedDeltaTime { get; internal set; }

	/// <summary>Seconds of game time since the script host started, without those the game was paused.</summary>
	public static double TotalTime { get; internal set; }

	/// <summary>Seconds since the script host started, those the game was paused included.</summary>
	public static double UnpausedTime { get; internal set; }

	/// <summary>Frames updated since the script host started.</summary>
	public static long FrameCount { get; internal set; }
}
