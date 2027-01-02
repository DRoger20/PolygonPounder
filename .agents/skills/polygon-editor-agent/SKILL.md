---
name: polygon-editor-agent
description: How an AI agent builds and checks a game scene by driving the Polygon Pounder editor through its JSON agent API (Editor --mcp as an MCP server, --agent-commands or --agent), and how to add commands to that API.
---

# Driving the editor as an agent

The editor's agent API (`Engine/Source/Editor/AgentApi.h`) runs JSON commands on a headless editor: the same session
functions the panels use, so everything is undoable and saved as ordinary scene files.

## Running it

As an MCP server, so an MCP client (Claude Code, an IDE agent) gets every command as a tool:

```
claude mcp add polygon-editor -- <build>/Engine/Editor --project <MyGame> --new-project MyGame --mcp
```

`--new-project MyGame` creates the project from the template the first time (Project.json, `Scenes/Main.scene.json`,
`CMakeLists.txt`, `Source/MyGameGameModeBase.h/.cpp` and `Source/Spinner.h/.cpp`) and opens it as it is every time
after. The name is PascalCase: it names the game's C++ module. Run `Compile` before anything that needs the code; the
start scene's cube runs the `Spinner` class once it is compiled, and the game mode (Project.json's `GameMode`) gives the
player a `DefaultPawn` at the Player Start. With `--csharp` the project has C# scripts instead (`Scripts/Spin.cs`,
whose class is `MyGame.Spin`); the `polygon-gameplay` skill is about the C++ side.

`--mcp` speaks JSON-RPC 2.0 over standard input and output (`Editor/McpServer.h`). Each tool's input schema is the
command's argument schema, its result is the command's response as JSON text (`isError` when it failed), and a
`Screenshot` also returns the picture, so the agent sees it without opening the file.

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

- Collider shapes besides `Box`, `Sphere` and `Capsule` come from a mesh: the Collider's `"Mesh"`, or the one the
  entity's MeshRenderer draws. `"Shape": "ConvexHull"` wraps it tightly, for things that move (rocks, crates);
  `"Shape": "Mesh"` is its exact triangles, for level geometry, which does not move (or only as a `Kinematic` body).
  If an entity falls through or does not move, `GetLog` says why it has no physics body.
- Ground, walls and trigger volumes need only a Collider: by itself it is solid and stays where it is. Add a `RigidBody`
  to what falls (the default `Type`, `Dynamic`) and to what your code moves (`Kinematic`).
- A body of several shapes, such as a table, is a `RigidBody` with a Collider on each entity below it that is solid (the
  plate, the legs); its own entity needs none. A trigger below a body or a `Character` goes along with it, for what it
  sees or reaches.
- Things that hang, swing or slide have a `Joint` next to their `RigidBody` and `Collider`: `"Type"` is `Fixed`, `Ball`,
  `Hinge`, `Slider` or `Distance`, `"Connected"` the entity that holds it (leave it out for the world), `"Anchor"` and
  `"Axis"` are in the entity's own space (before its scale). The pose in the scene is the joint's zero, so place things
  where they belong closed and at rest. A door: `"Joint": { "Type": "Hinge", "Anchor": [-0.5, 0, 0], "Limits": true,
  "LimitMax": 90 }`. Put further joints of a body on child entities. `GetEntity` shows a joint's `Position` while
  playing, and `GetLog` why one holds nothing. `"BreakForce"` (newtons; a hanging kilogram pulls with 10) and
  `"BreakTorque"` make it break when it has to hold more; 0 never does.
- Lamps, torches and headlights: `"PointLight": { "Color": [1, 0.75, 0.45], "Intensity": 8, "AttenuationRadius": 9 }`
  shines all around, `"SpotLight": { "Intensity": 40, "AttenuationRadius": 14, "InnerConeAngle": 15, "OuterConeAngle":
  25 }` along the entity's -Z axis (angles from the middle of the cone). `Intensity` is the brightness at 1 m, compared
  to a DirectionalLight's, and at 3 m a ninth of it is left, so a lamp under a ceiling needs 10 to 40. Keep
  `AttenuationRadius` as small as looks right, and turn `CastShadows` off for the many small ones: that is what lights
  cost. A mesh around the light, such as a bulb, shadows it unless its MeshRenderer has `"CastShadows": false`; give it
  an `EmissiveColor` so that it glows. A larger `SourceRadius` makes softer shadows. Indoors, a DirectionalLight only
  comes in where walls and roof let it. Metals need an Environment to reflect, or they are nearly black.
- Music: `"AudioSource": { "Sound": "Music/Theme.ogg", "Group": "Music", "Spatial": false, "Loop": true, "PlayOnStart": true }`.
  Options menus set a volume per `Group` (Effects, Music, Voice, Interface). A cave or a hall echoes with a
  `"ReverbZone": { "Size": [20, 8, 20], "Volume": 0.5, "DecayTime": 3 }` around it.
- Ground with hills: `CreateLandscape { "Name": "Valley", "TilesX": 8, "TilesZ": 8, "Spacing": 1 }` makes 512 x 512 m of
  solid, flat ground around the middle of the world (or with the heights of a `Heightmap`), and `EditLandscape` shapes it
  with a list of `Strokes`. In this order they make a country: `{ "Tool": "Noise", "Amount": 40, "NoiseSize": 140 }` for
  hills everywhere; `Raise` with a large `Radius` and `"Falloff": 1` along a `Way` for mountains, and `Noise` with a small
  `NoiseSize` over them; `{ "Tool": "Flatten", "Way": [[-200, 100], [0, 60], [200, 40]], "Radius": 20, "Height": 2,
  "EndHeight": 10 }` for a road or a place to build on, `Smooth` along the same way; then `{ "Tool": "Paint", "Layer": 2,
  "MinSlope": 32 }` for rock where it is steep and a `Way` with another layer for the road. `DescribeLandscape { "Places":
  [[x, z], ...] }` gives the height, slope and layers of the ground, to put things onto it: a character's or a box's
  Position is that Height plus half of its own. The layers' colours and textures are properties of the `Landscape`
  component (`Layer1Color`, `Layer1Texture` and so on). `Spacing` makes larger ground with the same detail per square.
- Effects are `ParticleSystem` components, several on entities below each other for one effect. Smoke:
  `"ParticleSystem": { "Texture": "builtin:Smoke", "ImageColumns": 2, "ImageRows": 2, "Lit": true, "SpawnRate": 10,
  "Lifetime": [3, 5], "Speed": [0.6, 1], "Size": [0.5, 0.8], "EndScale": 3.5, "StartColor": [0.35, 0.35, 0.35, 0.5],
  "EndColor": [0.45, 0.45, 0.45, 0] }`. Flames: the same texture with `"Blend": "Additive", "SpawnRate": 60, "Lifetime":
  [0.6, 1.2], "ShapeRadius": 0.25, "ConeAngle": 4, "Speed": [0.6, 1.6], "Acceleration": [0, 1.2, 0], "Size": [0.35,
  0.55], "EndScale": 0.3, "Stretch": 0.3, "StartColor": [1, 0.3, 0.04, 0.3], "EndColor": [1, 0.08, 0, 0], "Intensity":
  2.6`, a PointLight beside them and thin smoke above. Sparks have no texture, but `"Stretch": 0.03`, `"Intensity": 8`
  and gravity as their `Acceleration`. An explosion plays once: `"Loop": false, "Duration": 0.1, "SpawnRate": 0,
  "BurstCount": 40`, with `"Shape": "Sphere"`, high `Speed` and `Drag`. Ranges are [least, most], particles come out
  along the entity's +Y axis, and there are at most `MaxParticles`, so `SpawnRate` times the lifetime has to be below
  that. `"Collision": "Bounce"` has particles bounce off colliders and come to rest (`Bounce`, `Friction`), `"End"` ends
  them there (rain on a roof). `"Mesh": "builtin:Cube"` (or a stone's) makes them debris that is lit and casts shadows;
  let it shrink away with `"EndScale": 0, "ScaleDelay": 0.9`. `"TrailTime": 0.3` draws a tail behind each. A `Trail`
  component leaves a ribbon behind its entity: smoke behind a rocket, or with `"Facing": "Entity"` a sword's swing, as
  wide as `Width` along the entity's Y axis. While nothing plays, `Screenshot` shows effects as they are after `ParticleSeconds` (2 by default): take several
  for an explosion.
- What the game spawns, such as that explosion (with `"DestroyWhenFinished": true`), a bullet or an enemy, is a prefab:
  build it in the scene, `SavePrefab { "Entity": "Explosion", "Path": "Prefabs/Explosion.prefab.json" }`, and
  `DestroyEntity` what the scene does not need.
- A large world is several scenes: one with an entity for each piece (`"LevelStreaming": { "Scene":
  "Scenes/Village.scene.json", "LoadDistance": 150 }`), which is there while the camera is near. The pieces are not shown
  while the scene is edited; `Play` and `Step` show them. `Project.json`'s `LoadingScene` plays while the game opens
  another scene; `Step` waits for what is read, so it is not seen there.
- What a scene has several of, such as enemies, lamps or trees, is a prefab with an instance each
  (`InstantiatePrefab`), so that it can be changed in one place later. Edit an instance as any entity: the scene saves
  what it changes only, and `GetEntity` lists that under `Prefab.Changes`. To change all of them, change one and
  `ApplyPrefab` it, or edit the prefab's file: the next command sees it. `RevertPrefab` takes changes back, of the whole
  instance, a `Component` or a `Property`. In a file, `{ "Id": 7, "Prefab": "Prefabs/Lamp.prefab.json", "Components": {
  "Transform": { "Position": [2, 0, 0] } } }` is an instance that stands somewhere. Keep the ids of a prefab's entities
  when you rewrite its file, since instances know its parts by them.
- Players and creatures that walk have a `Character` next to a `Collider`, and no `RigidBody`: `"Collider": { "Shape":
  "Capsule", "HalfExtents": [0.3, 0.6, 0.3] }, "Character": {}` is a person of 1.8 m, whose position is 0.9 m above the
  feet. A script sets `Character.Move` to the velocity to walk with, adds to `Character.Velocity` to jump when
  `OnGround`, and turns the entity itself. To look one over without a script, set `"Move"` in the scene, play, and read
  `Velocity`, `OnGround` and `Ground` with `GetEntity`. What it walks on needs a Collider too.
- Characters that find their own way (`AAIController` in C++, `Navigation` in C#) need a nav mesh: an entity with
  `"NavMeshBounds": { "Size": [40, 10, 40] }` around the ground they may walk on, for a character of `AgentRadius` and
  `AgentHeight`. Everything solid that stays where it is counts, by its Collider. Check it with `Screenshot { "Path":
  "Shots/Nav.png", "ShowNavMesh": true }`, which draws it green, and `FindPath { "From": "Guard", "To": [4, 0, -6] }`
  (entities or points): `Partial` means that no way leads there. Doors have to be wider than twice the radius.
- What collides with what: a Collider's `"Layers"` and `"CollidesWith"` are sums of bits (layer 0 is 1, layer 1 is 2,
  layer 2 is 4, ...; all of them is 4294967295, the default of `CollidesWith`). Two colliders meet only if each is in a
  layer the other collides with: `"Layers": 2, "CollidesWith": 4294967293` is a thing in layer 1 that passes through its
  own kind. Scripts pass such a sum to `Physics.Raycast` and `OverlapSphere` to look in some layers only.
- Refer to entities by path of names (`"Board/Ball"`, stable) or by the `"#index.generation"` handles responses give
  (they change after Undo, Redo, OpenScene and Stop).
- A user interface is entities with a `Widget` component (where on the screen) and a `TextBlock` or `Image` (what is
  there). Units are pixels of a screen 1080 high (shortest side), y down; anchors, 0 to 1, say which point of the parent
  widget, or of the screen, it hangs from, and `Alignment` which point of the widget is held there. A score in the top
  right corner: `"Widget": { "AnchorMin": [1, 0], "AnchorMax": [1, 0], "Alignment": [1, 0], "Position": [-30, 30],
  "Size": [400, 60] }, "TextBlock": { "Text": "Score: 0", "FontSize": 44, "Justification": "Right" }`. Anchors 0, 0 and
  1, 1 with size 0, 0 fill the parent: put a whole menu below such a widget and switch its `Visible`. Later entities are
  drawn over earlier ones, children over their parent. Screenshots show the interface, with `"Camera": "Scene"` also in
  a scene without a camera.
- A health or loading bar is a widget with a `ProgressBar` component over an `Image`, which is the empty part: `"Widget": {
  "Size": [400, 32] }, "Image": { "Color": [0.2, 0.2, 0.2, 0.8] }, "ProgressBar": { "Percent": 0.75, "FillColor": [0.8,
  0.15, 0.1, 1], "BorderPadding": [4, 4] }`. `BarFillType` is the way it fills (`LeftToRight`, `BottomToTop`...).
- A name over a character is a child entity of it, with `"Transform": { "Position": [0, 1.2, 0] }, "Widget": { "Space":
  "World", "Alignment": [0.5, 1], "Size": [300, 40] }, "TextBlock": { "Text": "Astrid", "Justification": "Center" }`.
  The widget hangs from where its entity is in the world: above the head and not inside a mesh, which would hide it
  (`HideBehindObjects`). Anchors mean nothing there. A health bar goes below it, as a widget of its own.
- A button is a widget with a `Button` component, whose colours its Image takes while the mouse is on it: `"Widget": {
  "Size": [240, 64] }, "Image": { "Color": [0.1, 0.35, 0.75, 1] }, "TextBlock": { "Text": "Play", "Justification":
  "Center", "VerticalAlignment": "Center" }, "Button": { "HoveredColor": [0.2, 0.48, 0.9, 1], "PressedColor": [0.06, 0.24,
  0.55, 1] }`. Clicks call the actor's `OnClicked` in C++, and `OnButtonClicked(Entity button)` of C# scripts on the
  button or on any entity above it.
- Read the `Warnings` of every response: a misspelt property or a wrong type is skipped, never fatal, and the warning
  names it. Fix and send `SetComponents` again.
- `Select { "Entities": ["Lamp", "Board/Ball"] }` selects several at once for the user to see and go on with; `GetScene`
  lists what is selected as `SelectedEntities`, the last one also as `Selection`.
- `GetScene` shows the tree; `GetEntity` shows every value. `SaveScene { "Path": "Scenes/Main.scene.json" }` writes
  the file (folders are created); name it as the project's `StartScene` in `Project.json`.

## Checking it

- `Screenshot { "Path": "Shots/a.png", "Camera": "Scene" }` renders what the game's camera sees; with the editor
  camera, `"Focus": "Board/Ball"` frames an entity. Look at the image.
- `Play`, `Step { "Frames": 90 }`, then `GetEntity` or `Screenshot`, then `Stop`, which restores the scene. Physics,
  audio and C# scripts run as in the game. While playing, `GetEntity`'s `RunningClasses` (C++) and `RunningScripts`
  (C#) list what the entity's objects hold now (class and current values), so keep game state (score, lives, game over)
  in `UPROPERTY(VisibleAnywhere)` members or public script fields where an agent can read it. `GetWorld()->QuitGame()`
  or a script calling `Application.Quit()` ends play: `Step` stops there and its result has `"Quit": true`. While the
  game has paused itself (`SetGamePaused`, `Application.IsPaused`) the result has `"GamePaused": true`: frames go on, but
  nothing moves until the game's menu lets it play on. When the game opens another scene (`OpenLevel`, `Scene.Load`),
  `Step` and `GetScene` have its path as `PlayingScene`, and the commands see its entities; `Stop` brings the edited scene
  back. Saved games are in the project's `Saved/SaveGames` folder: delete a file there to play as if for the first time.
- A menu or a level can differ from the project: an entity with `"WorldSettings": { "GameMode": "None" }` plays the
  scene without a game mode, so without a player that captures the mouse, and a class's name there replaces the
  project's.
- Playing it: `SetInput { "Keys": ["Left", "Space"] }` holds those keys (and releases all others) from the next
  `Step` on, as C#'s `Input` reads them: a key that goes down is "pressed" in exactly one frame. Hold a key for one
  `Step { "Frames": 1 }` and release it with `SetInput { "Keys": [] }` to tap it. `MouseButtons` and
  `MousePosition` work the same way.
- A gamepad: `SetInput { "GamepadButtons": ["FaceBottom"], "GamepadAxes": { "LeftY": 1 } }`, with the names of C#'s
  `GamepadButton` and `GamepadAxis`. In a menu one of whose buttons has `"DefaultFocus": true`, `DPadDown` goes to the next
  button and `FaceBottom` presses it, each held for a `Step` and released for one; call `SetInput {}` once before the
  first `Step`, so that there is a screen.
- Clicking a button: `SetInput { "MouseOver": "Menu/Play", "MouseButtons": ["Left"] }`, `Step`, `SetInput {}`, `Step`.
  `MouseOver` puts the cursor on the middle of a widget, for a `ScreenSize` of 800 x 450 unless given (the size of a
  Screenshot). Buttons hear nothing while the game has the mouse captured (a game mode's player controller without
  `bShowMouseCursor`), nor when another widget covers them; `GetEntity` shows the Button's `State`.
- Code: `CreateClass { "Name": "Door", "Parent": "Actor" }` writes `Source/Door.h` and `Door.cpp` (a project without
  C++ code is prepared for it first); edit them with file tools, then `Compile` (its `Output` has the compilers' errors
  with file and line; on a failure the code that ran before stays). `ListClasses` lists the C++ classes (`Classes`, with
  each one's `Parent`; `Abstract` and `NotPlaceable` ones, which the game makes itself, are not for entities) and the
  C# ones (`Scripts`); `DescribeClass` gives a class's fields in the format scenes store
  them and the component that runs it: give an entity a C++ class with `"Actor": { "Classes": [ { "Class": "Door" } ] }`.
  Compiled while playing, C++ code is loaded when play stops; `ReloadCode` loads what was compiled elsewhere.
- Classes without compiling: `SaveBlueprint { "Path": "Blueprints/Door.blueprint", "Blueprint": { "Parent": "Actor",
  "Variables": [...], "Nodes": [...] } }` makes the class `Door` of a graph of nodes, and entities have it as they have
  C++ ones. Its description has a whole example. `ListBlueprintNodes { "Category": "Flow" }` has the nodes with their
  settings, inputs and outputs (without a category all, which is long), and `DescribeClass` what a class has for `Call`,
  `GetVariable` and `SetVariable`. Mind the `Warnings`: a node that is wrong does nothing, nor does anything after it.
  `GetBlueprint` gives the document back with its `Problems`. While playing, `RunningClasses` shows its variables, and
  `GetLog` what `Print` nodes say. Without `Position`s the nodes are arranged for people to read.
- `GetLog { "Since": N }` returns new log lines (script exceptions, warnings) and `Next` for the following call.
- Shipping it: `SaveScene`, `Compile`, then `ExportGame { "Path": "Export" }` makes a folder (relative to the
  project; the project template's .gitignore ignores `Export/`) that runs the game without the editor; its `Executable`
  is named after the project. It exports the files on disk, so it warns about unsaved changes, and it fails, writing
  nothing, if the code is not compiled or the start scene is missing. The editor of a debug build warns that its games
  are not for others: export with that of a Release build. Project.json's `"Window": { "Title", "Width", "Height",
  "Fullscreen", "Resizable" }` sets up the game's window (edit the file with file tools), and `"Rendering": {
  "AntiAliasing": 4, "ShadowMapSize": 2048 }` how much is done for its looks: 1 and 1024 are for slow computers.
  (Point and spot lights share a map of twice that size.) `Icon.png` in the project, best 256 pixels wide with nothing
  around the picture, or the image that `"Icon"` names, is the game's icon. `"ExportIgnore": [ "*.psd",
  "Textures/Drafts" ]` leaves out what the game does not need. Players need to install nothing: a game with C# scripts
  has .NET in its `DotNet` folder. Look at the export's `Warnings` for what it could not bring.
- Meshes beyond the built-in ones are model files in the project: write an .obj with file tools (metres, +Y up,
  counter-clockwise faces) and set `"MeshRenderer": { "Mesh": "Models/Rock.obj" }`. If it cannot load, `GetLog`
  says why.
- Characters and other models that move: `DescribeModel { "Path": "Models/Hero.fbx" }` lists a file's meshes,
  animations (`"Models/Hero.fbx#Walk"`, with their length) and bones. `InstantiatePrefab` makes a root with an
  `AnimationPlayer` and an entity per part below it, not one per bone. Choose what plays with `SetComponents`:
  `"AnimationPlayer": { "Animation": "Models/Hero.fbx#Walk" }`; a `Screenshot` while not playing shows the pose at its
  `Position` (seconds). Put things in a hand with `"BoneAttachment": { "Bone": "Hand_R" }` on an entity below the root.
  For a player that walks, see Animated characters in the `polygon-gameplay` skill.
- Footsteps and hits: `SetAnimationEvents { "Animation": "Models/Hero.fbx#Walk", "Events": [{ "Time": 0.2, "Name":
  "Footstep" }] }` replaces an animation's events, and `DescribeModel` lists them. Find the times with `Screenshot`s at
  several `Position`s.
- `"AnimationLayer": { "Animation": "Models/Hero.fbx#Reload", "Bone": "Spine" }` on the model plays another animation
  from that bone on, over what the player plays.
- `InstantiatePrefab { "Path": "Models/Ship.fbx" }` adds a model (.fbx, .obj) as entities: a root named after the
  file, an entity per node (an OBJ's `o` objects), and the meshes as parts, `"Mesh": "Models/Ship.fbx#Hull"`, with
  their materials' colours and textures. For colours, give an .obj a material library: `mtllib Rock.mtl` and
  `usemtl Moss` in the .obj, `newmtl Moss` / `Kd 0.2 0.5 0.1` / `map_Kd Moss.png` in Rock.mtl, beside it. Other
  maps: `norm` (normal map, green up), `map_Pm` / `Pm` (metallic), `map_Pr` / `Pr` (roughness), `map_Ke` / `Ke`
  (emission; values above 1 brighten it), each a factor its map multiplies. The MeshRenderer properties are
  `NormalTexture`, `MetallicTexture`, `RoughnessTexture`, `OcclusionTexture`, `EmissiveTexture`, `EmissiveColor` and
  `EmissiveIntensity`; a glowing sign is `"EmissiveColor": [1, 0.5, 0], "EmissiveIntensity": 3`. Metallic,
  roughness and occlusion are read from the red channel; for one packed glTF, ORM or ARM image, set all three to it
  with `"RoughnessChannel": "Green", "MetallicChannel": "Blue"` (and `Metallic` 1, which the map multiplies).
  `BaseColor`'s alpha (times the texture's) does nothing until `"AlphaMode"` is `"Blend"` (glass, water: `"BaseColor":
  [0.6, 0.8, 1, 0.3]`) or `"Cutout"` (leaves, fences: holes where alpha is below `AlphaCutoff`, 0.5). Set
  `"DoubleSided": true` on planes that are seen from both sides. In an .mtl that is `d 0.3`, or `map_d` with the same
  image as `map_Kd`. A node
  with several materials gets a child entity per material, named after it. Images inside an .fbx are textures of
  their own, `"Texture": "Models/Ship.fbx#Wood.png"`; to change one, save a file where the model names it and
  instantiate again, or set the property to another file. Use `GetEntity` on the result to see the names.
- Surfaces that a MeshRenderer's values and maps cannot give (two textures mixed, glowing cracks, flowing water, dirt
  from noise) are materials: `SaveMaterial { "Path": "Materials/Lava.material", "Material": { ... } }` writes a graph of
  nodes, and `"MeshRenderer": { "Mesh": ..., "Material": "Materials/Lava.material" }` uses it in place of its other
  values. `ListMaterialNodes { "Category": "Math" }` has the nodes with their inputs and properties; without a category
  it has all, and the inputs of the surface itself. An input is `"3"` or `"3.RGB"` (a node, or one of its outputs) or
  numbers. Name what should differ between variants with `ScalarParameter`, `VectorParameter` or a `TextureSample`'s
  `Name`, and make the variants children: `{ "Parent": "Materials/Lava.material", "Parameters": { "Glow": [0, 0.3, 1,
  1] } }`. What differs from mesh to mesh is `CustomData`, four numbers of the MeshRenderer that the Custom Data node
  gives. A material that does not compile is refused, with what is wrong at which node; warnings name inputs that were
  left out. Look at it with a `Screenshot` with `Focus`; `ParticleSeconds` is also the time that moving ones have had.

## A whole game, as an example

`Samples/FallingBlocks` is an original falling-block puzzle made this way and nothing else: a new C# project, two C#
scripts written with file tools (`Scripts/Board.cs` keeps Score, Lines, GameOver and the Grid in public fields and
draws one cube per cell), and `Build.json`, the commands that build the scripts and set up and save the scene. Its
README walks through it; `Tests/Scripting/Editor/TestFallingBlocks.cpp` repeats it from an empty folder and plays the
game with `SetInput` and `Step`, checking cleared rows, score and game over through `RunningScripts`. Set a script's
fields for a deterministic run the way the test does (`SetComponents` with the Script component, here a fixed piece
`Sequence`) before `Play`.

## Adding a command

1. Add it in `FAgentApi::Add...Commands` (`AgentApi.cpp`): name, description, an `Arguments(...)` schema, whether it
   edits the scene (then it runs as one undo step), and the handler. Read arguments with `ReadString`, `ReadEntity`,
   and so on, which set the error; put skipped details in `Call.Warnings`.
2. Change the scene only through `FEditorSession` (or `FEditor` for play, compiling and the game's code).
3. Test it in `Tests/Editor/TestAgentApi.cpp` with `FAgentFixture` (`Tests/Editor/AgentFixture.h`: `Ok`, `Error`,
   `Run`), failures included. The MCP server lists it as a tool by itself.
