---
name: polygon-code-style
description: Unreal Engine style C++ conventions for Polygon Pounder - naming, formatting, headers. Use whenever writing or reviewing C++ in this repo.
---

# Polygon Pounder code style (Unreal C++)

## Naming

- Types are `PascalCase` with a prefix: `F` structs/classes, `E` enums, `I` interfaces (pure virtual), `T` templates,
  and for gameplay classes (`Engine/Source/Gameplay`, games' code) `A` for actors (`AActor` and what derives from it)
  and `U` for other `UObject`s (`UActorComponent`, `UWorld`, `UClass`). Scenes and the editor name those classes
  without the prefix (`ADoor` is "Door").
- Functions, methods, variables, members: `PascalCase` (`GetWorldMatrix`, `NumAlive`, `FrameDeltaSeconds`).
- Constructor parameters that would shadow a member use an `In` prefix (`InFixedDeltaSeconds`).
- Booleans read as questions where practical (`IsValid`, `HasComponent`).
- Globals use a `G` prefix and live in an anonymous namespace in the `.cpp`.
- Constants: `PascalCase`, `constexpr`/`inline constexpr`.
- Macros: `PP_` prefix (`PP_CHECK`, `PP_LOG`).
- Use the sized aliases from `Core/CoreTypes.h` (`int32`, `uint32`, `uint8`...). Avoid raw `int` except when an
  external API requires it.
- No namespaces for engine code (Unreal style); anonymous namespaces for file-local helpers.

## Formatting

- Tabs, width 4. Allman braces. 120 columns. Pointer/reference attach to the type (`FEntity* Entity`).
- Always brace `if`/`for`/`while` bodies, even single statements.
- `.clang-format` in the repo root is authoritative. Run it on new files.
- `#pragma once` in headers. Include the matching header first in a `.cpp`, then engine headers, then third
  party, then the standard library.

## Language

- C++20. `[[nodiscard]]` where ignoring the result is a bug.
- Use `PP_CHECK`/`PP_CHECKF` for programmer errors (invariants). Use return values for expected failures.
- No exceptions in engine code. No `dynamic_cast` and no `typeid` of objects: in gameplay code `Cast<T>` and `IsA` go
  through `UClass`, which compares classes by name, because a game module and the program each have their own copy of
  the engine's classes. (`FTypeIds` names static types with `typeid(T)` to give them the same id in every image.)
- Prefer `const` correctness; mark single-argument constructors `explicit`.
- No raw owning pointers - use `std::unique_ptr` or containers.
- Document non-obvious contracts with `/** */` comments; do not narrate obvious code.
