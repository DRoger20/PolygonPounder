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

The tests also pass in Release (`-DCMAKE_BUILD_TYPE=Release` in a folder of its own, `build-release`), which CI builds on
every system. What differs there asks `bIsDebugBuild` (`Core/BuildConfiguration.h`). Exact comparisons of computed floats
may hold in one configuration only: compare with `doctest::Approx` and a tolerance.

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

## Graphics tests

- Live in `Tests/Graphics/`. They create a headless `FRenderDevice` with validation on and finish with
  `CHECK(Device->GetErrorCount() == 0)`; a validation message is a failing test.
- Render to an offscreen target and read it back with `ReadbackTexture`; assert on pixel values.
- Test shaders live in `Tests/Shaders/` and are compiled to headers by `PP_CompileShaders`
  (`Foo.vert` becomes `Foo_vert.spv.h` with `Foo_vert_spv`).
- Run with `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json` to force the software driver.
- Swapchain tests: build with X11 (see AGENTS.md) and run `xvfb-run -a ./build-x11/Tests/PolygonPounderTests`.
- Under sanitizers the test binary keeps driver libraries loaded and suppresses leaks that originate inside
  Mesa/loader/validation-layer libraries (see `TestMain.cpp`); leaks in engine code still fail the run.

## Feature test scene (planned)

A dedicated scene exercises every component and the whole scripting API. Whenever a component or script API is
added, extend that scene and its test. Track this in `docs/ROADMAP.md`.
