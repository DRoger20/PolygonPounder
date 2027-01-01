---
name: polygon-scripting
description: How to extend Polygon Pounder's C# scripting API (new native functions, new managed types) and how to test scripts end to end.
---

# Extending C# scripting

Read the "Scripting" section of `AGENTS.md` first. The pieces:

| Piece | Where |
| --- | --- |
| .NET host, script lifecycle, native API functions | `Engine/Source/Scripting/ScriptHost.cpp` |
| Function tables shared with C# | `Engine/Source/Scripting/ScriptNativeApi.h` and `Engine/Managed/PolygonPounder.Scripting/Internal/NativeApi.cs`, `Internal/Bridge.cs` |
| Hand-written C# API | `Engine/Managed/PolygonPounder.Scripting/*.cs` |
| Generated component classes | `ScriptBindingGenerator.cpp`, output in `build/Managed/Generated/EngineComponents.g.cs` |
| Native tests | `Tests/Scripting/TestScripting.cpp` |
| C# test scripts | `Tests/Scripts/*.cs` (namespace `TestScripts`) |

## Exposing a component

Reflect it (see `polygon-add-component`). The build regenerates the C# class; nothing else is needed.

A game's components work the same way through the game's own binding generator (`RunScriptBindingTool`,
`PP_AddScriptBindings`); see AGENTS.md. To test a new kind of game type, extend `Tests/Scripting/TestGameTypes.h` and
use it from `Tests/Scripts/ApiCoverage.cs` through the generated `TestGame` namespace.

## Adding a native function for C#

1. Append a field to `FScriptNativeApi` (`ScriptNativeApi.h`) and the same field, same position, to `NativeApi`
   (`NativeApi.cs`). Use only fixed-size types: `int32`/`int`, `uint32`/`uint`, `uint64`/`ulong` (entity handles),
   `float`, `double`, `uint8`/`byte` for booleans, pointers. Strings are `const uint8*` plus `int32` length (UTF-8,
   not NUL terminated).
2. Bump `CurrentVersion` in both structs.
3. Implement it in the anonymous namespace of `ScriptHost.cpp`, reaching the scene through `GContext`, and register
   it in `MakeNativeApi`. Resolve entities with `ResolveEntity`; return an `EScriptStatus` for failures instead of
   asserting, because bad input from a script must never crash the engine.
4. Wrap it in public C# API that turns statuses into exceptions (`InvalidOperationException` for invalid entities or
   missing components, `ArgumentException` for bad values), with XML docs (the build treats missing docs as errors).

Managed entry points called by native code live in `Bridge.cs` as `[UnmanagedCallersOnly]` methods listed in
`ManagedApi`; each must catch every exception.

## Script fields

A script's public fields and get/set properties of the supported types are its script fields (`Internal/ScriptFields.cs`).
Their values are stored natively in `FScriptEntry::Fields` (one entry per script in `FScriptComponent::Scripts`) and
applied by `FScriptManagedApi::SetScriptField` before OnStart; `DescribeScript` lists them with defaults (the agent API's `DescribeClass`). To support a new field type, add it everywhere `FDynamicValue` is
handled: the variant and `GetDynamicValueType`/`MakeDynamicValue` (`Core/Reflection`), the serializer's
`WriteValue`/`ReadValue`, `MarshalValue`/`UnmarshalValue` in `ScriptHost.cpp`, and `FieldType`, `Encode` and `TryRead`
in `ScriptFields.cs`, with tests on each side.

## Hot reload

`FScriptHost::ReloadAssemblies` must leave nothing in the engine assembly that references a script type, or the old
assembly can never unload: anything new in `Bridge.cs` that stores script types or instances (dictionaries, caches,
delegates) must be cleared in `UnloadScriptAssemblies`. The reload tests (`FReloadFixture`) copy
`Tests/ReloadScripts/V1` into a temp folder, load it, copy `V2` over it and reload; they check
`GetNumUnloadingScriptContexts() == 0`. Add a class to both versions to test a new reload behaviour.

## Finding ways

`Navigation.FindPath(from, to)` gives the points to walk to one after the other, over the scene's nav mesh (an entity with
a NavMeshBounds component), or null. A script walks its Character along them by setting `Move`; the example is in
`Navigation.cs`. `IsPartial` says that the goal cannot be reached. `ProjectPoint`, `Raycast` (true if a wall or an edge
is in the way) and `TryGetRandomReachablePoint` ask about the nav mesh. Following a goal that moves, and walking around
others, is up to the script: in C++, `AAIController` does both.

`Scene.TryGetLandscapeHeight(place, out float height)` is the height of a landscape's ground above or below a place, and
false beside it.

## Scenes and saved games

- `Scene.Load("Scenes/Level2.scene.json")` plays another scene from the next frame on, `Scene.Restart()` this one anew,
  and `Scene.Path` is the one that plays. All scripts get OnDestroy; static members stay until the game ends, so keep
  the score there. An `Entity` kept in one is not valid any more.
- `SaveGame.Save("Slot 1", progress)` and `SaveGame.Load<Progress>("Slot 1")` save an object of a class of the game's:
  its public fields and get/set properties, with lists, arrays, dictionaries with string keys and further classes in
  them. Something that cannot be saved (an entity, a script, a class in place of its base) throws and names the member.
- `Internal/SaveData.cs` must not cache types or use `JsonSerializer`, which does: the assemblies would not unload.
  `TestScripting.cpp` checks this with a reload after a save.

## C# pitfalls

- Property setters on a struct returned by value do not compile (CS1612). Anything a script assigns through
  (`entity.Transform.Position = ...`) must be a class, or reached by `ref readonly`.
- Static readonly fields of the generated classes cache type and property indices for the life of the process:
  lookups go by name, never by index, so they stay correct across hosts.

## Testing

1. Write the script in `Tests/Scripts` (each class's doc comment says what the native test expects).
2. Drive it from `Tests/Scripting/TestScripting.cpp` with `FScriptFixture`: `AddScripted(Name, "TestScripts.X")`,
   `Update()` / `Host->FixedUpdate(...)`, then check engine state and the captured log (`CountLog`, `CountErrors`).
3. Add every new API to `Tests/Scripts/ApiCoverage.cs`, including its failure cases (`Throws<...>`).
4. Build and run `PolygonPounderScriptingTests` under the sanitizers, plus the main test executable.
