using System.Text;

namespace PolygonPounder.Internal;

/// <summary>UTF-8 conversions for strings crossing into native code.</summary>
internal static unsafe class Utf8
{
	public static string Decode(byte* data, int length)
	{
		return length <= 0 || data == null ? string.Empty : Encoding.UTF8.GetString(data, length);
	}

	public static byte[] Encode(string text) => Encoding.UTF8.GetBytes(text);
}
