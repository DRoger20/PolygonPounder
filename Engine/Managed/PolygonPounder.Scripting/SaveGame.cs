using System;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>
/// Saves the player's progress and loads it again, under names, the slots. A saved game is an object of a class of the
/// game's own:
/// <code>
/// public class Progress
/// {
///     public int Coins;
///     public string Level = "";
///     public List&lt;string&gt; OpenDoors = new();
/// }
///
/// SaveGame.Save("Slot 1", new Progress { Coins = 3, Level = Scene.Path });
/// Progress? progress = SaveGame.Load&lt;Progress&gt;("Slot 1");
/// </code>
/// Its public fields that are not readonly and its public properties that can be read and set are saved. They can be
/// numbers, bool, string, enums, the vectors and Quaternion of System.Numerics, <see cref="Asset"/>, and arrays,
/// lists, dictionaries with string keys and further classes and structs of these. Entities and scripts cannot be saved,
/// since those are others the next time: save their names. Members can be added and removed later: what a file does not
/// have stays as the constructor leaves it, and what the class does not have any more is skipped.
///
/// Slots are files in the folder the system keeps such things in (in the editor, the project's Saved folder). Their
/// names have 1 to 64 letters without accents, digits, spaces, "-" and "_"; always write a slot's name the same way,
/// since some systems tell upper case from lower case.
/// </summary>
public static class SaveGame
{
	/// <summary>
	/// Saves an object in a slot, in place of what the slot had. Returns false, after the engine logs why, if it cannot
	/// be written; the slot then keeps what it had.
	/// </summary>
	/// <exception cref="NotSupportedException">The object holds something that cannot be saved; the message names it.
	/// </exception>
	public static unsafe bool Save(string slot, object data)
	{
		ArgumentNullException.ThrowIfNull(slot);
		ArgumentNullException.ThrowIfNull(data);
		byte[] name = Utf8.Encode(slot);
		byte[] text = SaveData.Write(data);
		fixed (byte* nameData = name)
		fixed (byte* textData = text)
		{
			return Native.Api.SaveGame(nameData, name.Length, textData, text.Length) == 1;
		}
	}

	/// <summary>
	/// What a slot has, or null if it is empty or cannot be read, which is logged. Values that do not fit their member
	/// any more are skipped with a warning.
	/// </summary>
	/// <exception cref="NotSupportedException">The class has something that cannot be saved; the message names it.
	/// </exception>
	public static unsafe T? Load<T>(string slot)
		where T : class, new()
	{
		ArgumentNullException.ThrowIfNull(slot);
		byte[] name = Utf8.Encode(slot);
		fixed (byte* nameData = name)
		{
			byte* data = null;
			int length = 0;
			if (Native.Api.LoadGame(nameData, name.Length, &data, &length) != 1)
			{
				return null;
			}
			// A copy: reading it may load assets, and the engine reuses the memory of the text it returned.
			byte[] text = new ReadOnlySpan<byte>(data, length).ToArray();
			var result = new T();
			return SaveData.Read(text, result, $"The game saved in '{slot}'") ? result : null;
		}
	}

	/// <summary>True if the slot has a saved game.</summary>
	public static unsafe bool Exists(string slot)
	{
		ArgumentNullException.ThrowIfNull(slot);
		byte[] name = Utf8.Encode(slot);
		fixed (byte* data = name)
		{
			return Native.Api.HasSavedGame(data, name.Length) == 1;
		}
	}

	/// <summary>Empties a slot. Returns false if it was empty.</summary>
	public static unsafe bool Delete(string slot)
	{
		ArgumentNullException.ThrowIfNull(slot);
		byte[] name = Utf8.Encode(slot);
		fixed (byte* data = name)
		{
			return Native.Api.DeleteSavedGame(data, name.Length) == 1;
		}
	}

	/// <summary>The slots that have a saved game, sorted by name.</summary>
	public static unsafe string[] GetSlots()
	{
		byte* data = null;
		int length = 0;
		Native.Api.GetSaveSlots(&data, &length);
		return Utf8.Decode(data, length).Split('\n', StringSplitOptions.RemoveEmptyEntries);
	}
}
