---
name: polygon-add-component
description: Step by step recipe for adding a new ECS component to Polygon Pounder, from struct to reflection, tests and scripting exposure.
---

# Adding a component

This is about the engine's ECS components (data on entities, `F<Name>Component`). A game's behaviour is a C++
`UActorComponent` or `AActor` class instead: see the `polygon-gameplay` skill.

1. Define a plain struct `F<Name>Component` in `Engine/Source/Core/Components.h` (or a feature header once the
   module exists). Components are data only; logic lives in systems or `FScene` helpers.
2. Give every field a sensible default so `AddComponent<T>()` yields a valid component.
3. If the component links entities (like `FHierarchyComponent`), expose all mutation through `FScene` so both
   directions stay consistent.
4. Reflect it in `RegisterEngineTypes` (`Engine/Source/Core/EngineTypes.cpp`): register any enum it uses first, then
   `RegisterComponent<F<Name>Component>("<Name>", "One line description")` with a `Property<&...>` (or
   `AssetProperty<&...>` for uint32 asset ids) per field. Drop the `b` prefix of bools and the `Id` suffix of asset
   ids in reflected names. Add the name to the list in the `Engine types cover every engine component` test.
   Reflection is what makes the component saveable, editable and scriptable, so do not skip it.
5. Add unit tests in `Tests/` covering add/get/remove, defaults, destruction of the owning entity, and any
   behaviour specific to the component.
6. Extend the feature test scene so the component is exercised end to end.
7. Scripting needs nothing more: the C# class is generated from the reflection data at build time. Check its name
   and properties in `build/Managed/Generated/EngineComponents.g.cs`, and extend `Tests/Scripts/ApiCoverage.cs` if
   it adds a property type or behaviour scripts rely on. Once the editor exists, add inspector support with tests.
8. Update `docs/ROADMAP.md`.
