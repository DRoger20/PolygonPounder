# Polygon Pounder

A production-grade 3D game engine for Windows, macOS and Linux, written in C++20 with CMake.
See `docs/ROADMAP.md` for status and `AGENTS.md` for development rules.

See `AGENTS.md` for prerequisites (Vulkan SDK or packages, glslang, GLFW system libraries, the .NET 10 SDK for C#
scripting).

To make games, build the engine in Release (the default) and open the editor. Games it exports (File > Export Game...)
are for other people's machines too:

```
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
build-release/Engine/Editor --project MyGame --new-project MyGame
```

To work on the engine, build it in Debug, which finds more errors and is much slower:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
# add -DPP_HEADLESS_PLATFORM=ON on machines with no windowing system
cmake --build build
ctest --test-dir build --output-on-failure
```
