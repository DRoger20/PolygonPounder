---
name: polygon-add-component
description: Step by step recipe for adding a new ECS component to Polygon Pounder, from struct to tests, editor and scripting exposure.
---

# Adding a component

1. Define a plain struct `F<Name>Component` in `Engine/Source/Core/Components.h` (or a feature header once the
   module exists). Components are data only; logic lives in systems or `FScene` helpers.
2. Give every field a sensible default so `AddComponent<T>()` yields a valid component.
3. If the component links entities (like `FHierarchyComponent`), expose all mutation through `FScene` so both
   directions stay consistent.
4. Add unit tests in `Tests/` covering add/get/remove, defaults, destruction of the owning entity, and any
   behaviour specific to the component.
5. Extend the feature test scene so the component is exercised end to end.
6. Once the editor and scripting layers exist: add inspector fields, serialization, and a C# binding, each
   with tests.
7. Update `docs/ROADMAP.md`.
