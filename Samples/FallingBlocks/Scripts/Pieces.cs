using System;
using System.Collections.Generic;
using System.Numerics;

namespace FallingBlocks;

/// <summary>The seven shapes of four cells, named after the letters they look like, and their colours.</summary>
public static class Pieces
{
	public const string Names = "IOTSZJL";

	/// <summary>Cells of each piece unturned, as (x, y) in its box, y up.</summary>
	private static readonly (int X, int Y)[][] s_Shapes =
	{
		new[] { (0, 2), (1, 2), (2, 2), (3, 2) }, // I
		new[] { (0, 0), (1, 0), (0, 1), (1, 1) }, // O
		new[] { (0, 1), (1, 1), (2, 1), (1, 2) }, // T
		new[] { (0, 1), (1, 1), (1, 2), (2, 2) }, // S
		new[] { (0, 2), (1, 2), (1, 1), (2, 1) }, // Z
		new[] { (0, 2), (0, 1), (1, 1), (2, 1) }, // J
		new[] { (2, 2), (0, 1), (1, 1), (2, 1) }, // L
	};

	/// <summary>Linear colours, as MeshRenderer.BaseColor takes them.</summary>
	private static readonly Vector4[] s_Colors =
	{
		new(0.890f, 0.147f, 0.089f, 1.0f), // I: coral
		new(0.073f, 0.604f, 0.342f, 1.0f), // O: mint
		new(0.933f, 0.538f, 0.051f, 1.0f), // T: gold
		new(0.100f, 0.342f, 0.890f, 1.0f), // S: sky
		new(0.393f, 0.171f, 0.787f, 1.0f), // Z: lilac
		new(0.711f, 0.420f, 0.171f, 1.0f), // J: sand
		new(0.890f, 0.171f, 0.420f, 1.0f), // L: rose
	};

	/// <summary>The side of the square box a piece turns in.</summary>
	public static int BoxSize(char piece) => piece switch
	{
		'I' => 4,
		'O' => 2,
		_ => 3,
	};

	/// <summary>The piece's cells in its box after the given quarter turns clockwise.</summary>
	public static IEnumerable<(int X, int Y)> Cells(char piece, int turns)
	{
		int size = BoxSize(piece);
		foreach ((int x, int y) in s_Shapes[Index(piece)])
		{
			(int turnedX, int turnedY) = (x, y);
			for (int turn = 0; turn < turns; turn++)
			{
				// A quarter turn clockwise with y up: right goes down, top goes right.
				(turnedX, turnedY) = (turnedY, size - 1 - turnedX);
			}
			yield return (turnedX, turnedY);
		}
	}

	public static Vector4 Color(char piece) => s_Colors[Index(piece)];

	private static int Index(char piece)
	{
		int index = Names.IndexOf(piece);
		if (index < 0)
		{
			throw new ArgumentException($"'{piece}' is not a piece", nameof(piece));
		}
		return index;
	}
}
