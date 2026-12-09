---
name: polygon-editor-agent
description: How an AI agent builds and checks a game scene by driving the Polygon Pounder editor through its JSON agent API (Editor --agent-commands / --agent), and how to add commands to that API.
---

# Driving the editor as an agent

The editor's agent API (`Engine/Source/Editor/AgentApi.h`) runs JSON commands on a headless editor: the same session
functions the panels use, so everything is undoable and saved as ordinary scene files.

## Running it

Batch, for one-shot work (exit code 1 if a command failed; later commands are then skipped):

```
build/Engine/Editor --project MyGame --agent-commands commands.json --agent-output responses.json
```

`commands.json` is an array of requests: `{ "Command": "CreateEntity", "Args": { ... } }`. A session, for back and
forth: `Editor --project MyGame --agent` reads one request per line on standard input and writes one response per
line on standard output. Log messages go to standard error. `--scene FILE` and `--play` apply first.

Start with `{ "Command": "Help" }` (every command with a JSON schema of its arguments) and
`{ "Command": "ListComponentTypes" }` (every component, property, type and enum value).

## Building a scene

- Create entities with their components in one command; values use the scene file format
  (`Core/SceneSerializer.h`), entity values are references:

  ```json
  { "Command": "CreateEntity", "Args": { "Name": "Ball", "Parent": "Board", "Components": {
      "Transform": { "Position": [0, 3, 0] },
      "MeshRenderer": { "Mesh": "builtin:Sphere", "BaseColor": [0.9, 0.3, 0.2, 1] },
      "Collider": { "Shape": "Sphere", "HalfExtents": [0.5, 0, 0], "Restitution": 0.5 },
      "RigidBody": { "Mass": 1 } } } }
  ```

- Refer to entities by path of names (`"Board/Ball"`, stable) or by the `"#index.generation"` handles responses give
  (they change after Undo, Redo, OpenScene and Stop).
- Read the `Warnings` of every response: a misspelt property or a wrong type is skipped, never fatal, and the warning
  names it. Fix and send `SetComponents` again.
- `GetScene` shows the tree; `GetEntity` shows every value. `SaveScene { "Path": "Scenes/Main.scene.json" }` writes
  the file (folders are created); name it as the project's `StartScene` in `Project.json`.

## Checking it

- `Screenshot { "Path": "Shots/a.png", "Camera": "Scene" }` renders what the game's camera sees; with the editor
  camera, `"Focus": "Board/Ball"` frames an entity. Look at the image.
- `Play`, `Step { "Frames": 90 }`, then `GetEntity` or `Screenshot`, then `Stop`, which restores the scene. Physics,
  audio and C# scripts run as in the game.
- Scripts: write C# under the project's script project, `BuildScripts` (its `Output` has the compiler's errors),
  `ListScriptClasses`, `DescribeScript` (fields in the format a Script component stores them).
- `GetLog { "Since": N }` returns new log lines (script exceptions, warnings) and `Next` for the following call.

## Adding a command

1. Add it in `FAgentApi::Add...Commands` (`AgentApi.cpp`): name, description, an `Arguments(...)` schema, whether it
   edits the scene (then it runs as one undo step), and the handler. Read arguments with `ReadString`, `ReadEntity`,
   and so on, which set the error; put skipped details in `Call.Warnings`.
2. Change the scene only through `FEditorSession` (or `FEditor` for play, builds and scripts).
3. Test it in `Tests/Editor/TestAgentApi.cpp` with `FAgentFixture` (`Ok`, `Error`, `Run`), failures included.
