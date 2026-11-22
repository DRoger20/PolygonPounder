# Polygon Pounder

A production-grade 3D game engine for Windows, macOS and Linux, written in C++20 with CMake.
See `docs/ROADMAP.md` for status and `AGENTS.md` for development rules.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```
