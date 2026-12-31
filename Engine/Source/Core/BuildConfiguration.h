#pragma once

/**
 * True in builds that are for finding errors in the engine (CMake's Debug): without optimisation, and on Windows with
 * Microsoft's debug libraries, which only come with Visual Studio. False in those that games are made and given to
 * others with (Release).
 */
#ifdef NDEBUG
inline constexpr bool bIsDebugBuild = false;
#else
inline constexpr bool bIsDebugBuild = true;
#endif
