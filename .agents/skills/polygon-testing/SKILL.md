---
name: polygon-testing
description: How to write, run and organise Polygon Pounder unit tests (doctest) including sanitizers and the all-features test scene.
---

# Testing in Polygon Pounder

Testing is the top priority. If it is not tested, it does not work.

## Running

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
cmake --build build && ctest --test-dir build --output-on-failure
```

Run a subset: `./build/Tests/PolygonPounderTests -tc="*Scene*"`.

Headless hosts: configure with `-DPP_HEADLESS_PLATFORM=ON` so GLFW uses its Null platform. Window tests skip
(rather than fail) if no windowing system can be initialised.

## Writing tests

- One file per area in `Tests/`, named `Test<Area>.cpp`. New `.cpp` files are picked up automatically
  (re-run CMake).
- Framework: doctest (`TEST_CASE`, `CHECK`, `REQUIRE`, `CHECK_THROWS`).
- Test names are sentences describing behaviour: `"Scene rejects hierarchy cycles and invalid parents"`.
- Cover the happy path, edge cases (empty, null, stale handles) and failure paths.
- `PP_CHECK` failures throw in the test binary (see `TestMain.cpp`). Because `PP_CHECK` is a statement macro,
  wrap it: `CHECK_THROWS([&] { Call(); }());`.
- Tests that install a log sink must restore it with `FLog::SetSink(nullptr)`.
- Tests must be deterministic and must not touch the network or the user's file system outside a temp dir.

## Feature test scene (planned)

A dedicated scene exercises every component and the whole scripting API. Whenever a component or script API is
added, extend that scene and its test. Track this in `docs/ROADMAP.md`.
