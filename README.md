# Polygon Pounder

A production-grade 3D game engine for Windows, macOS and Linux, written in C++20 with CMake.
See `docs/ROADMAP.md` for status and `AGENTS.md` for development rules.

See `AGENTS.md` for prerequisites (Vulkan SDK or packages, glslang, GLFW system libraries, the .NET 10 SDK for C#
scripting).

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
# add -DPP_HEADLESS_PLATFORM=ON on machines with no windowing system
cmake --build build
ctest --test-dir build --output-on-failure
```
