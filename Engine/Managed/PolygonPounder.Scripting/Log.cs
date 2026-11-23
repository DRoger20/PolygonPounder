using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>Writes messages to the engine log (category "Script").</summary>
public static class Log
{
	/// <summary>An informational message.</summary>
	public static void Info(string message) => Write(3, message);

	/// <summary>Something unexpected that the game can continue from.</summary>
	public static void Warning(string message) => Write(2, message);

	/// <summary>Something went wrong.</summary>
	public static void Error(string message) => Write(1, message);

	/// <summary>Verbosity values match the engine's ELogVerbosity.</summary>
	internal static unsafe void Write(int verbosity, string message)
	{
		byte[] bytes = Utf8.Encode(message);
		fixed (byte* data = bytes)
		{
			Native.Api.Log(verbosity, data, bytes.Length);
		}
	}
}
