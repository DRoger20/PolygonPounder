# FallingBlocks

An original falling-block puzzle, made entirely through the editor's agent API the way an AI agent makes a game: no
manual steps in the editor. It is also the agent API's end to end test (`Tests/Scripting/Editor/TestFallingBlocks.cpp`
does all of this again from an empty folder and plays the game).

## Playing it

```
Editor --project Samples/FallingBlocks
```

Compile the scripts (Ctrl+B), press Play and click the viewport. Left and Right move the falling piece, Up turns it,
Down makes it fall faster and Space drops it at once. Full rows clear and score (100, 400, 900 or 1600 points for one
to four rows at once); every 10 rows the pieces fall faster. When a new piece has no room the game is over, and Enter
starts a new one. Escape quits (in the editor, it stops playing). The Board entity's script fields set the well's
size, the speed and the seed of the piece order.

To play it without the editor, export it (File > Export Game..., or from the command line) and run the
`FallingBlocks` executable in the folder it makes (the machine needs Vulkan and the .NET 10 runtime):

```
Editor --project Samples/FallingBlocks --export Samples/FallingBlocks/Export
```

## How it was made

1. A new project: `Editor --project <folder> --new-project FallingBlocks --csharp` (Project.json, the C# project, a start
   scene and the template's Spin.cs, which the agent deleted).
2. The game's rules, written as C# scripts with the agent's own file tools: `Scripts/Board.cs` (the well, the falling
   piece, input, clearing rows, score, and one cube per cell to draw it) and `Scripts/Pieces.cs` (the seven shapes
   and their colours).
3. `Build.json`, run with `Editor --project <folder> --agent-commands Build.json`: compiles the scripts, replaces the
   template's cube and ground with the well, points the camera at it, adds the Board entity with its script, and saves
   the start scene, `Scenes/Main.scene.json`.
4. Playing it through the API: `Play`, then `SetInput` to press keys and `Step` to run frames, reading the board with
   `GetEntity` (its `RunningScripts` hold the live Score, Lines, GameOver, the falling Piece and the Grid) and looking
   with `Screenshot { "Camera": "Scene" }`.
