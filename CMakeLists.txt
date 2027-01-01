cmake_minimum_required(VERSION 3.25)
# De-duplicate libraries on link lines where the linker allows it (CMake 3.29+). Apple's linker otherwise warns
# about the engine libraries that appear more than once because the modules depend on each other.
if (POLICY CMP0156)
	cmake_policy(SET CMP0156 NEW)
endif()
# Release is what games are made with; developers of the engine ask for Debug. Set before project(), which otherwise
# chooses Debug for MSVC and no build type at all, so without optimisation, for other compilers.
get_property(PP_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if (NOT PP_MULTI_CONFIG AND NOT DEFINED CMAKE_BUILD_TYPE AND NOT DEFINED ENV{CMAKE_BUILD_TYPE})
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel")
endif()
# C is only needed for third party single file libraries (miniaudio); engine code is C++20.
project(PolygonPounder VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PP_BUILD_TESTS "Build the Polygon Pounder unit tests" ON)
option(PP_ENABLE_SANITIZERS "Enable ASan/UBSan (GCC/Clang) or ASan (MSVC)" OFF)
option(PP_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)

include(cmake/PPSanitizers.cmake)

# Game modules (the C++ code of games, see cmake/PPGameModule.cmake) are shared libraries with their own copy of the
# engine code they use. So the static libraries hold code that works at any address, and no symbol is visible from
# outside: the copies of the program and its modules must not mix. Symbols GCC makes unique in the process would do so
# regardless, and keep modules from being unloaded.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# Third party dependencies are pinned to exact release tags. Some older ones declare a CMake minimum that
# CMake 4 no longer accepts, so allow them to configure.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

FetchContent_Declare(glm
	GIT_REPOSITORY https://github.com/g-truc/glm.git
	GIT_TAG 1.0.1
	GIT_SHALLOW TRUE
	SYSTEM)
FetchContent_Declare(glfw
	GIT_REPOSITORY https://github.com/glfw/glfw.git
	GIT_TAG 3.4
	GIT_SHALLOW TRUE
	SYSTEM)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
# Headless build hosts (CI containers without X11/Wayland dev packages) fall back to GLFW's Null platform.
option(PP_HEADLESS_PLATFORM "Build GLFW with only the Null platform (no windowing system)" OFF)
if (PP_HEADLESS_PLATFORM)
	set(GLFW_BUILD_X11 OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
endif()
# stb has no releases; pinned to an exact commit. Header-only, no CMake project of its own.
FetchContent_Declare(stb
	GIT_REPOSITORY https://github.com/nothings/stb.git
	GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799
	SYSTEM)
# nlohmann/json: the engine's JSON document type (scenes, prefabs, editor and agent protocols). Header only.
FetchContent_Declare(nlohmann_json
	GIT_REPOSITORY https://github.com/nlohmann/json.git
	GIT_TAG v3.12.0
	GIT_SHALLOW TRUE
	SYSTEM)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
# ufbx: reads FBX and OBJ model files (mesh assets). One C file; the engine compiles it itself
# (PolygonPounderUfbx), so only the sources are fetched.
FetchContent_Declare(ufbx
	GIT_REPOSITORY https://github.com/ufbx/ufbx.git
	GIT_TAG v0.24.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR DoNotAddSubdirectory
	SYSTEM)
# meshoptimizer: simpler versions of meshes for the distance (Core/MeshSimplifier.cpp).
FetchContent_Declare(meshoptimizer
	GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
	GIT_TAG v1.3
	GIT_SHALLOW TRUE
	SYSTEM)
set(MESHOPT_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glm glfw stb nlohmann_json ufbx meshoptimizer)

# NVRHI publishes no release tags, so it is pinned to an exact commit. Its Vulkan-Headers dependency is fetched
# by NVRHI itself at the tag it was tested with.
option(PP_WITH_GRAPHICS "Build the NVRHI/Vulkan graphics module" ON)
if (PP_WITH_GRAPHICS)
	FetchContent_Declare(nvrhi
		GIT_REPOSITORY https://github.com/NVIDIA-RTX/NVRHI.git
		GIT_TAG bf0bbd9b666a7297492beb1999a4ddc0dfded143
		GIT_SHALLOW FALSE
		SYSTEM)
	set(NVRHI_WITH_VULKAN ON CACHE BOOL "" FORCE)
	set(NVRHI_WITH_VALIDATION ON CACHE BOOL "" FORCE)
	set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
	set(NVRHI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
	set(NVRHI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(nvrhi)
	find_package(Vulkan REQUIRED)
	if (APPLE)
		include(cmake/PPMacVulkan.cmake)
	endif()
endif()

# Jolt Physics: rigid bodies and collision. Pinned to a release tag; its CMake project lives in the Build folder.
# Instruction set extensions beyond SSE4.2 are disabled so exported games run on any reasonably modern x86-64 CPU.
option(PP_WITH_PHYSICS "Build the Jolt Physics module" ON)
if (PP_WITH_PHYSICS)
	FetchContent_Declare(JoltPhysics
		GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
		GIT_TAG v5.3.0
		GIT_SHALLOW TRUE
		SOURCE_SUBDIR Build
		SYSTEM)
	set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
	set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
	set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
	set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
	set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
	set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
	set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
	set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
	set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
	# Jolt's own profiler and debug drawing, which its Release builds have too: the engine uses neither.
	set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
	set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
	set(USE_AVX OFF CACHE BOOL "" FORCE)
	set(USE_AVX2 OFF CACHE BOOL "" FORCE)
	set(USE_AVX512 OFF CACHE BOOL "" FORCE)
	set(USE_LZCNT OFF CACHE BOOL "" FORCE)
	set(USE_TZCNT OFF CACHE BOOL "" FORCE)
	set(USE_F16C OFF CACHE BOOL "" FORCE)
	set(USE_FMADD OFF CACHE BOOL "" FORCE)
	if (PP_ENABLE_SANITIZERS AND MSVC)
		# Jolt otherwise replaces the Debug flags with its own, which include /RTC1 (incompatible with ASan).
		set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
	endif()
	FetchContent_MakeAvailable(JoltPhysics)
endif()

# Recast Navigation: nav meshes (Recast) and paths over them (Detour), as in Unreal. Pinned to a release tag. Only the
# sources are fetched; the engine compiles the two libraries it uses itself (Engine/CMakeLists.txt).
option(PP_WITH_NAVIGATION "Build the Recast navigation module" ON)
if (PP_WITH_NAVIGATION)
	FetchContent_Declare(recastnavigation
		GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
		GIT_TAG v1.6.0
		GIT_SHALLOW TRUE
		SOURCE_SUBDIR DoNotAddSubdirectory
		SYSTEM)
	FetchContent_MakeAvailable(recastnavigation)
endif()

# miniaudio: audio device I/O, decoding (WAV, FLAC, MP3, Ogg Vorbis via its bundled stb_vorbis) and mixing.
# Pinned to a release tag. Only the sources are fetched; the engine compiles its single implementation file itself
# (Engine/ThirdParty/Miniaudio) so no miniaudio CMake options or extra targets leak into the build.
option(PP_WITH_AUDIO "Build the miniaudio audio module" ON)
if (PP_WITH_AUDIO)
	FetchContent_Declare(miniaudio
		GIT_REPOSITORY https://github.com/mackron/miniaudio.git
		GIT_TAG 0.11.26
		GIT_SHALLOW TRUE
		SOURCE_SUBDIR DoNotAddSubdirectory
		SYSTEM)
	FetchContent_MakeAvailable(miniaudio)
endif()

# Dear ImGui: the immediate mode UI of the editor and of in-game debug UI (module PolygonPounderUi). Pinned to a
# release of its docking branch, which the editor's dockable panels need. It has no CMake project of its own; the
# engine compiles the sources it uses (Engine/CMakeLists.txt).
option(PP_WITH_EDITOR "Build the UI module and the editor (needs the graphics module)" ON)
if (PP_WITH_EDITOR AND NOT PP_WITH_GRAPHICS)
	message(STATUS "PP_WITH_EDITOR is ignored: the editor needs PP_WITH_GRAPHICS")
	set(PP_WITH_EDITOR OFF)
endif()
if (PP_WITH_EDITOR)
	FetchContent_Declare(imgui
		GIT_REPOSITORY https://github.com/ocornut/imgui.git
		GIT_TAG v1.93.1-docking
		GIT_SHALLOW TRUE
		SOURCE_SUBDIR DoNotAddSubdirectory
		SYSTEM)
	FetchContent_MakeAvailable(imgui)
	# Transform gizmos for the editor viewport. No recent release tags exist, so a commit is pinned.
	FetchContent_Declare(imguizmo
		GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
		GIT_TAG 5b473bc30438dc128520b90b688745bca85c4a91
		GIT_SHALLOW FALSE
		SOURCE_SUBDIR DoNotAddSubdirectory
		SYSTEM)
	FetchContent_MakeAvailable(imguizmo)
	# Native open and save dialogs for the editor. On Linux through xdg-desktop-portal (D-Bus, libdbus-1-dev) rather
	# than GTK, with X11 parent windows only: Wayland support would need wayland-scanner at build time.
	FetchContent_Declare(nfd
		GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
		GIT_TAG v1.4.1
		GIT_SHALLOW TRUE
		SYSTEM)
	set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(NFD_INSTALL OFF CACHE BOOL "" FORCE)
	set(NFD_PORTAL ON CACHE BOOL "" FORCE)
	set(NFD_WAYLAND OFF CACHE BOOL "" FORCE)
	set(NFD_X11 ON CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(nfd)
endif()

# C# scripting: the .NET SDK builds the managed API and hosts the runtime. See cmake/PPDotNet.cmake.
option(PP_WITH_SCRIPTING "Build C# scripting (needs the .NET 10 SDK)" ON)
if (PP_WITH_SCRIPTING)
	include(cmake/PPDotNet.cmake)
endif()

function(PP_ApplyCompileOptions Target)
	if (WIN32)
		# Vulkan (VK_USE_PLATFORM_WIN32_KHR, set by NVRHI) and other headers pull in <windows.h>, whose min/max
		# macros break std::min/std::max and glm. Every engine translation unit must see the same definitions.
		target_compile_definitions(${Target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
	endif()
	if (MSVC)
		target_compile_options(${Target} PRIVATE /W4 /permissive- /utf-8)
		if (PP_WARNINGS_AS_ERRORS)
			target_compile_options(${Target} PRIVATE /WX)
		endif()
	else()
		target_compile_options(${Target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
		if (PP_WARNINGS_AS_ERRORS)
			target_compile_options(${Target} PRIVATE -Werror)
		endif()
		if (PP_ENABLE_SANITIZERS)
			target_compile_options(${Target} PRIVATE ${PP_SANITIZER_COMPILE_OPTIONS})
			target_compile_definitions(${Target} PRIVATE PP_SANITIZERS_ENABLED=1)
			target_link_options(${Target} PRIVATE -fsanitize=address,undefined)
		endif()
	endif()
endfunction()

# Copies the shared libraries an executable links (such as nethost.dll for scripting on Windows) next to it, so it
# runs straight from the build tree. Only Windows needs this: elsewhere those libraries are linked statically.
function(PP_CopyRuntimeDlls Target)
	if (WIN32)
		add_custom_command(TARGET ${Target} POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:${Target}> $<TARGET_FILE_DIR:${Target}>
			COMMAND_EXPAND_LISTS)
	endif()
endfunction()

# Copies the C++ runtime of MSVC next to a program that goes to other people's machines: Windows does not come with it, and
# Microsoft lets programs carry it. That of Debug builds may not be passed on, so those programs run only where Visual
# Studio is installed. Other systems have the runtime of their compiler.
function(PP_CopyCompilerRuntime Target)
	if (NOT MSVC)
		return()
	endif()
	set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
	include(InstallRequiredSystemLibraries)
	if (NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
		message(WARNING "The C++ runtime to give to others was not found in Visual Studio: exported games will need the "
			"Visual C++ Redistributable where they run")
		return()
	endif()
	set(Copy copy_if_different ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} $<TARGET_FILE_DIR:${Target}>)
	add_custom_command(TARGET ${Target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E "$<IF:$<CONFIG:Debug>,true,${Copy}>"
		COMMAND_EXPAND_LISTS
		VERBATIM)
endfunction()

# Adds the engine's LeakSanitizer settings (Engine/Tools/SanitizerDefaults.cpp) to a program in sanitizer builds:
# suppressions for the Vulkan driver and the .NET runtime, which a program cannot free. Every program that creates a
# render device or starts .NET and runs under the sanitizers (tests, and programs the tests start) needs them.
function(PP_AddSanitizerDefaults Target)
	if (PP_ENABLE_SANITIZERS AND NOT MSVC)
		target_sources(${Target} PRIVATE "${PROJECT_SOURCE_DIR}/Engine/Tools/SanitizerDefaults.cpp")
	endif()
endfunction()

include(cmake/PPLicenses.cmake)
include(cmake/PPGameModule.cmake)
include(cmake/PPEmbedFile.cmake)
add_subdirectory(Engine)

if (PP_WITH_GRAPHICS)
	add_subdirectory(Samples)
endif()

if (PP_BUILD_TESTS)
	enable_testing()
	add_subdirectory(Tests)
endif()
