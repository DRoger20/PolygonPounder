cmake_minimum_required(VERSION 3.25)
project(PolygonPounder VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PP_BUILD_TESTS "Build the Polygon Pounder unit tests" ON)
option(PP_ENABLE_SANITIZERS "Enable ASan/UBSan (GCC/Clang only)" OFF)
option(PP_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)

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
FetchContent_MakeAvailable(glm glfw stb)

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
endif()

function(PP_ApplyCompileOptions Target)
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
			target_compile_options(${Target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
			target_compile_definitions(${Target} PRIVATE PP_SANITIZERS_ENABLED=1)
			target_link_options(${Target} PRIVATE -fsanitize=address,undefined)
		endif()
	endif()
endfunction()

add_subdirectory(Engine)

if (PP_WITH_GRAPHICS)
	add_subdirectory(Samples)
endif()

if (PP_BUILD_TESTS)
	enable_testing()
	add_subdirectory(Tests)
endif()
