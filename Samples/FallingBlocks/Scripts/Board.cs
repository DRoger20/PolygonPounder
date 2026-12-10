using System;
using System.Numerics;
using System.Text;
using PolygonPounder;

namespace FallingBlocks;

/// <summary>
/// A falling-block puzzle in a well of Width x Height cells. Pieces of four cells fall one row at a time: Left and
/// Right move the falling piece, Up turns it, Down makes it fall faster and Space drops it at once. A piece that
/// cannot fall further locks in place; full rows are cleared and score, and the rows above move down. The game is over
/// when a new piece has no room; Enter starts a new one.
///
/// The board draws itself with one cube per cell, children of its entity, so the entity's transform places the well:
/// cell (x, y) is at local (x, y, 0), row 0 at the bottom. Its public fields are its settings and, while it plays, its
/// state, which tools read to follow a game (Score, Lines, Level, GameOver, Piece and Grid).
/// </summary>
public sealed class Board : Script
{
	/// <summary>Cells across.</summary>
	public int Width = 10;

	/// <summary>Cells high.</summary>
	public int Height = 20;

	/// <summary>Seconds a piece takes to fall one row at level 1; each level is 15% faster.</summary>
	public float FallSeconds = 0.8f;

	/// <summary>Seconds per row while Down is held.</summary>
	public float SoftDropSeconds = 0.05f;

	/// <summary>Seeds the order of the pieces, so a game can be played again.</summary>
	public int Seed = 1;

	/// <summary>When set, the pieces come in this order instead (letters of Pieces.Names), over and over.</summary>
	public string Sequence = "";

	/// <summary>100 points for one row, 400 for two at once, 900 for three, 1600 for four.</summary>
	public int Score;

	/// <summary>Rows cleared.</summary>
	public int Lines;

	/// <summary>1, plus one for every 10 rows cleared.</summary>
	public int Level = 1;

	/// <summary>True once a new piece had no room.</summary>
	public bool GameOver;

	/// <summary>The falling piece's letter, or empty when the game is over.</summary>
	public string Piece = "";

	/// <summary>The cell of the falling piece's box at its bottom left (the box is Pieces.BoxSize cells wide).</summary>
	public int PieceX;

	/// <summary>See PieceX.</summary>
	public int PieceY;

	/// <summary>Quarter turns clockwise of the falling piece, 0 to 3.</summary>
	public int Turns;

	/// <summary>
	/// The locked cells, top row first, rows separated by '/': '.' for an empty cell, the piece's letter otherwise.
	/// </summary>
	public string Grid = "";

	private const float CellSize = 0.92f;
	private const float MinRowSeconds = 0.001f;
	/// <summary>Sideways shifts a turn may make to fit, in the order they are tried.</summary>
	private static readonly int[] s_TurnShifts = { 0, -1, 1, -2, 2 };

	private char[] m_Cells = Array.Empty<char>();
	private Entity[] m_CellEntities = Array.Empty<Entity>();
	private char[] m_Shown = Array.Empty<char>();
	private Asset m_Cube;
	private Random m_Random = new(1);
	private readonly char[] m_Bag = new char[Pieces.Names.Length];
	private int m_BagIndex;
	private int m_SequenceIndex;
	private float m_FallTimer;

	protected override void OnStart()
	{
		Width = Math.Clamp(Width, 4, 40);
		Height = Math.Clamp(Height, 4, 40);
		m_Cube = Assets.Load(AssetType.Mesh, "builtin:Cube");
		m_CellEntities = new Entity[Width * Height];
		m_Shown = new char[Width * Height];
		for (int y = 0; y < Height; y++)
		{
			for (int x = 0; x < Width; x++)
			{
				Entity cell = Scene.CreateEntity(FormattableString.Invariant($"Cell {x},{y}"));
				cell.Parent = Entity;
				Transform transform = cell.Transform;
				transform.Position = new Vector3(x, y, 0);
				transform.Scale = new Vector3(CellSize);
				m_CellEntities[y * Width + x] = cell;
			}
		}
		NewGame();
	}

	protected override void OnUpdate(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.Escape))
		{
			Application.Quit();
		}
		if (GameOver)
		{
			if (Input.WasKeyPressed(Key.Enter))
			{
				NewGame();
			}
		}
		else
		{
			Play(deltaTime);
		}
		Draw();
	}

	/// <summary>An empty well, the score at 0 and the first piece falling.</summary>
	private void NewGame()
	{
		m_Cells = new char[Width * Height];
		Array.Fill(m_Cells, '.');
		m_Random = new Random(Seed);
		m_BagIndex = m_Bag.Length;
		m_SequenceIndex = 0;
		Score = 0;
		Lines = 0;
		Level = 1;
		GameOver = false;
		UpdateGrid();
		Spawn();
	}

	private void Play(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.Left))
		{
			TryMove(-1, 0, Turns);
		}
		if (Input.WasKeyPressed(Key.Right))
		{
			TryMove(1, 0, Turns);
		}
		if (Input.WasKeyPressed(Key.Up))
		{
			TryTurn();
		}
		if (Input.WasKeyPressed(Key.Space))
		{
			while (TryMove(0, -1, Turns))
			{
			}
			Lock();
			return;
		}

		float rowSeconds = FallSeconds * MathF.Pow(0.85f, Level - 1);
		if (Input.IsKeyDown(Key.Down))
		{
			rowSeconds = MathF.Min(rowSeconds, SoftDropSeconds);
		}
		rowSeconds = MathF.Max(rowSeconds, MinRowSeconds);
		m_FallTimer += deltaTime;
		while (m_FallTimer >= rowSeconds)
		{
			m_FallTimer -= rowSeconds;
			if (!TryMove(0, -1, Turns))
			{
				Lock();
				return;
			}
		}
	}

	/// <summary>Puts the next piece at the top, or ends the game if it has no room there.</summary>
	private void Spawn()
	{
		char piece = NextPiece();
		int boxSize = Pieces.BoxSize(piece);
		Piece = piece.ToString();
		PieceX = (Width - boxSize) / 2;
		PieceY = Height - boxSize;
		Turns = 0;
		m_FallTimer = 0;
		if (!Fits(PieceX, PieceY, Turns))
		{
			GameOver = true;
			Piece = "";
		}
	}

	private char NextPiece()
	{
		foreach (char _ in Sequence)
		{
			// Letters that are not pieces are skipped; a sequence without any falls back to the shuffled order.
			char next = Sequence[m_SequenceIndex++ % Sequence.Length];
			if (Pieces.Names.Contains(next))
			{
				return next;
			}
		}
		// Every piece once in a shuffled round, then a new round.
		if (m_BagIndex >= m_Bag.Length)
		{
			Pieces.Names.CopyTo(m_Bag);
			m_Random.Shuffle(m_Bag);
			m_BagIndex = 0;
		}
		return m_Bag[m_BagIndex++];
	}

	private bool Fits(int pieceX, int pieceY, int turns)
	{
		foreach ((int x, int y) in Pieces.Cells(Piece[0], turns))
		{
			int cellX = pieceX + x;
			int cellY = pieceY + y;
			if (cellX < 0 || cellX >= Width || cellY < 0 || cellY >= Height || m_Cells[cellY * Width + cellX] != '.')
			{
				return false;
			}
		}
		return true;
	}

	private bool TryMove(int dx, int dy, int turns)
	{
		if (!Fits(PieceX + dx, PieceY + dy, turns))
		{
			return false;
		}
		PieceX += dx;
		PieceY += dy;
		Turns = turns;
		return true;
	}

	/// <summary>Turns clockwise; next to a wall or a block, the piece may shift sideways (up to two cells) to fit.</summary>
	private void TryTurn()
	{
		int turns = (Turns + 1) % 4;
		foreach (int shift in s_TurnShifts)
		{
			if (TryMove(shift, 0, turns))
			{
				return;
			}
		}
	}

	private void Lock()
	{
		foreach ((int x, int y) in Pieces.Cells(Piece[0], Turns))
		{
			m_Cells[(PieceY + y) * Width + PieceX + x] = Piece[0];
		}
		int cleared = ClearFullRows();
		if (cleared > 0)
		{
			Score += 100 * cleared * cleared;
			Lines += cleared;
			Level = 1 + Lines / 10;
		}
		UpdateGrid();
		Spawn();
	}

	/// <summary>Removes every full row, moving the rows above down; returns how many there were.</summary>
	private int ClearFullRows()
	{
		int cleared = 0;
		int write = 0;
		for (int read = 0; read < Height; read++)
		{
			bool full = Array.IndexOf(m_Cells, '.', read * Width, Width) < 0;
			if (full)
			{
				cleared++;
				continue;
			}
			if (write != read)
			{
				Array.Copy(m_Cells, read * Width, m_Cells, write * Width, Width);
			}
			write++;
		}
		Array.Fill(m_Cells, '.', write * Width, (Height - write) * Width);
		return cleared;
	}

	private void UpdateGrid()
	{
		StringBuilder grid = new(Height * (Width + 1));
		for (int y = Height - 1; y >= 0; y--)
		{
			grid.Append(m_Cells, y * Width, Width);
			if (y > 0)
			{
				grid.Append('/');
			}
		}
		Grid = grid.ToString();
	}

	/// <summary>Shows the locked cells and the falling piece, touching only the cells that changed.</summary>
	private void Draw()
	{
		char[] wanted = (char[])m_Cells.Clone();
		if (!GameOver)
		{
			foreach ((int x, int y) in Pieces.Cells(Piece[0], Turns))
			{
				wanted[(PieceY + y) * Width + PieceX + x] = Piece[0];
			}
		}
		for (int index = 0; index < wanted.Length; index++)
		{
			if (wanted[index] == m_Shown[index])
			{
				continue;
			}
			m_Shown[index] = wanted[index];
			Entity cell = m_CellEntities[index];
			if (wanted[index] == '.')
			{
				cell.RemoveComponent<MeshRenderer>();
				continue;
			}
			if (!cell.TryGetComponent(out MeshRenderer? renderer))
			{
				renderer = cell.AddComponent<MeshRenderer>();
				renderer.Mesh = m_Cube;
				renderer.Roughness = 0.4f;
			}
			renderer.BaseColor = Pieces.Color(wanted[index]);
		}
	}
}
