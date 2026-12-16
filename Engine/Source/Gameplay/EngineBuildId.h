#pragma once

/**
 * Names the engine code this image was built from: its sources, compiler and settings. A game module shares the memory
 * layouts and the code of the engine it was built with, so only a program with the same id can load it.
 */
const char* GetEngineBuildId();
