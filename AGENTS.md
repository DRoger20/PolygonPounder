# Polygon Pounder - Agent Guidelines

Polygon Pounder is a production-grade, simple and straightforward 3D game engine for Windows, macOS and
Linux (Ubuntu 24+). It is built almost entirely by AI agents, so these rules are the contract that keeps the
codebase consistent from one session to the next. No hacks, no shortcuts.

## Hard rules

1. **Stay inside the working directory.** Never read or reference code elsewhere on the machine.
2. **Work autonomously.** Ask the user only when it is truly necessary.
3. **Test everything.** Every behaviour change ships with unit tests. Run the full suite before every commit.
4. **Review before committing.** Do the review checklist below, then commit. Never commit failing tests, warnings
   or unformatted code.
5. **Match Unreal Engine C++ style** (see `.agents/skills/polygon-code-style/SKILL.md`).
6. **Update `docs/ROADMAP.md`** whenever a phase item is started or finished, so a later session can resume.

## Layout

| Path | Purpose |
| --- | --- |
| `Engine/Source/Core` | Static library `PolygonPounderCore`: types, logging, asserts, ECS, scene, timing |
| `Engine/Source/Platform` | Static library `PolygonPounderPlatform`: GLFW window, input state, application main loop |
| `Tests` | doctest unit tests, one `Test<Area>.cpp` per area |
| `docs/ROADMAP.md` | Phase plan and current status |
| `.agents/skills` | Task specific playbooks for agents |

Includes are rooted at `Engine/Source`, e.g. `#include "Core/Registry.h"`.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

On machines without a windowing system (CI containers, this sandbox) add `-DPP_HEADLESS_PLATFORM=ON`, which
builds GLFW with only its Null platform so window and application tests still run.

Warnings are errors. Debug builds should always be run with sanitizers before committing.

## Review checklist (before every commit)

- [ ] Builds with zero warnings on GCC/Clang (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`), and nothing
      is written that MSVC `/W4` would reject
- [ ] All tests pass, with ASan/UBSan enabled
- [ ] New behaviour has tests, including failure and edge cases
- [ ] Style matches the code style skill (tabs, Allman braces, `F`/`E`/`I`/`T` prefixes, `PascalCase`)
- [ ] No platform specific code outside a clearly named platform layer; no hard-coded paths
- [ ] Public headers are documented with `/** */` comments for non-obvious contracts
- [ ] No dead code, stray debugging output, or TODOs without a roadmap entry
- [ ] `docs/ROADMAP.md` is current

## Dependencies

Fetched with CMake `FetchContent`, pinned to exact tags. Current: glm 1.0.1, GLFW 3.4, doctest 2.4.11. Planned:
nvrhi (Vulkan), miniaudio, a 3D physics library, an FBX importer, a C# runtime host.

## Skills

- `polygon-code-style` - naming and formatting rules
- `polygon-testing` - how to write and run tests
- `polygon-add-component` - adding an ECS component end to end
