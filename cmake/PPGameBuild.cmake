# Writes the files with which games are compiled against this build of the engine, next to the programs that load them:
#
# - PolygonPounder.cmake, which a game's CMakeLists.txt includes (see PolygonPounder.cmake.in), and
# - GameBuild.json, which tells the editor how to run CMake (read by Editor/GameBuild.h).
#
# Both name files of this machine, so they belong to this build of the engine only.

# The editor runs without the environment of a compiler. Visual Studio's generators find MSVC by themselves; elsewhere the
# compiler and the build tool are named by their paths.
set(PP_GAME_GENERATOR "${CMAKE_GENERATOR}")
set(PP_GAME_CONFIGURE_OPTIONS "")
set(PP_GAME_BUILD_OPTIONS "")
set(PP_GAME_NO_SERVERS_OPTIONS "")
if (MSVC AND NOT CMAKE_GENERATOR MATCHES "^Visual Studio")
	if (MSVC_TOOLSET_VERSION EQUAL 145)
		set(PP_GAME_GENERATOR "Visual Studio 18 2026")
	elseif (MSVC_TOOLSET_VERSION EQUAL 143)
		set(PP_GAME_GENERATOR "Visual Studio 17 2022")
	elseif (MSVC_TOOLSET_VERSION EQUAL 142)
		set(PP_GAME_GENERATOR "Visual Studio 16 2019")
	else()
		message(WARNING "No Visual Studio generator is known for MSVC ${MSVC_VERSION}: the editor can only compile "
			"games when it is started from a developer prompt")
	endif()
endif()
if (PP_GAME_GENERATOR MATCHES "^Visual Studio")
	list(APPEND PP_GAME_CONFIGURE_OPTIONS "-A" "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
	# The installation the engine was built with, if there are several.
	if (CMAKE_CXX_COMPILER MATCHES "^(.*)/VC/Tools/MSVC/")
		list(APPEND PP_GAME_CONFIGURE_OPTIONS "-DCMAKE_GENERATOR_INSTANCE=${CMAKE_MATCH_1}")
	endif()
	list(APPEND PP_GAME_CONFIGURE_OPTIONS "-DCMAKE_CONFIGURATION_TYPES=$<CONFIG>")
	list(APPEND PP_GAME_BUILD_OPTIONS "--config" "$<CONFIG>" "--" "-nologo" "-verbosity:minimal")
	list(APPEND PP_GAME_NO_SERVERS_OPTIONS "-nodeReuse:false")
else()
	list(APPEND PP_GAME_CONFIGURE_OPTIONS
		"-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
		"-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
		"-DCMAKE_BUILD_TYPE=$<CONFIG>")
	if (APPLE)
		list(APPEND PP_GAME_CONFIGURE_OPTIONS
			"-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
			"-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
			"-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
	endif()
endif()

# The list as the text of a JSON array.
function(PP_MakeJsonArray OutText)
	set(Items "")
	foreach (Item IN LISTS ARGN)
		string(REPLACE "\\" "\\\\" Item "${Item}")
		string(REPLACE "\"" "\\\"" Item "${Item}")
		list(APPEND Items "\"${Item}\"")
	endforeach()
	list(JOIN Items ", " Text)
	set(${OutText} "[${Text}]" PARENT_SCOPE)
endfunction()
PP_MakeJsonArray(PP_GAME_CONFIGURE_JSON -G "${PP_GAME_GENERATOR}" ${PP_GAME_CONFIGURE_OPTIONS})
PP_MakeJsonArray(PP_GAME_BUILD_JSON ${PP_GAME_BUILD_OPTIONS})
PP_MakeJsonArray(PP_GAME_NO_SERVERS_JSON ${PP_GAME_NO_SERVERS_OPTIONS})

# What the engine's shaders are compiled with compiles the materials of games too (Editor/MaterialCompiler.h).
include("${CMAKE_CURRENT_LIST_DIR}/PPShaders.cmake")
set(PP_GAME_SHADER_COMPILER "")
if (PP_GLSLANG_VALIDATOR)
	file(TO_CMAKE_PATH "${PP_GLSLANG_VALIDATOR}" PP_GAME_SHADER_COMPILER)
endif()

# Games keep the files of each engine build apart, under a name of its own.
string(SHA256 PP_GAME_BUILD_HASH "${CMAKE_BINARY_DIR}")
string(SUBSTRING "${PP_GAME_BUILD_HASH}" 0 8 PP_GAME_BUILD_HASH)

set(PP_PROGRAM_DIR "$<TARGET_FILE_DIR:PolygonPounderHeaderTool>")
file(GENERATE OUTPUT "${PP_PROGRAM_DIR}/GameBuild.json" CONTENT
"{
	\"Format\": \"PolygonPounderGameBuild\",
	\"Version\": 1,
	\"Name\": \"$<CONFIG>-${PP_GAME_BUILD_HASH}\",
	\"CMake\": \"${CMAKE_COMMAND}\",
	\"ShaderCompiler\": \"${PP_GAME_SHADER_COMPILER}\",
	\"Configure\": ${PP_GAME_CONFIGURE_JSON},
	\"Build\": ${PP_GAME_BUILD_JSON},
	\"NoServers\": ${PP_GAME_NO_SERVERS_JSON}
}
")
configure_file("${PROJECT_SOURCE_DIR}/cmake/PolygonPounder.cmake.in" "${CMAKE_CURRENT_BINARY_DIR}/PolygonPounder.cmake.gen" @ONLY)
file(GENERATE OUTPUT "${PP_PROGRAM_DIR}/PolygonPounder.cmake" INPUT "${CMAKE_CURRENT_BINARY_DIR}/PolygonPounder.cmake.gen")
