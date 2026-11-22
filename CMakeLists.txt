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
FetchContent_MakeAvailable(glm)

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
			target_link_options(${Target} PRIVATE -fsanitize=address,undefined)
		endif()
	endif()
endfunction()

add_subdirectory(Engine)

if (PP_BUILD_TESTS)
	enable_testing()
	add_subdirectory(Tests)
endif()
