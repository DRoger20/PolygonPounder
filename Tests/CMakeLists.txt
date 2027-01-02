FetchContent_Declare(doctest
	GIT_REPOSITORY https://github.com/doctest/doctest.git
	GIT_TAG v2.4.11
	GIT_SHALLOW TRUE
	SYSTEM)
FetchContent_MakeAvailable(doctest)

file(GLOB PP_TEST_SOURCES CONFIGURE_DEPENDS *.cpp)

add_executable(PolygonPounderTests ${PP_TEST_SOURCES})
target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Core PolygonPounder::Platform doctest::doctest)

# C++ gameplay classes: those in Gameplay/Classes are the tests' own.
file(GLOB PP_GAMEPLAY_TEST_SOURCES CONFIGURE_DEPENDS Gameplay/*.cpp Gameplay/Classes/*.cpp)
target_sources(PolygonPounderTests PRIVATE ${PP_GAMEPLAY_TEST_SOURCES})
target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Gameplay PolygonPounderHeaderToolLib)
set(PP_TEST_CLASSES_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated/TestGameplay")
PP_GenerateClasses(PolygonPounderTests
	MODULE TestGameplay
	SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/Classes"
	OUTPUT_DIR "${PP_TEST_CLASSES_DIR}")
target_include_directories(PolygonPounderTests PRIVATE Gameplay/Classes "${PP_TEST_CLASSES_DIR}")

# Two versions of a game module, which the module tests load and swap, and libraries that they must refuse.
set(PP_TEST_GAME_MODULE_DIR "${CMAKE_CURRENT_BINARY_DIR}/GameModules")
foreach (Version V1 V2)
	PP_AddGameModule(Counter${Version} SOURCE_DIR GameModules/${Version} OUTPUT_DIR "${PP_TEST_GAME_MODULE_DIR}")
	PP_ApplyCompileOptions(Counter${Version})
	add_dependencies(PolygonPounderTests Counter${Version}Output)
endforeach()
foreach (Library WrongEngine NoModule)
	add_library(${Library} MODULE GameModules/Other/${Library}.cpp)
	target_link_libraries(${Library} PRIVATE PolygonPounder::Gameplay)
	get_target_property(PP_MODULE_SUFFIX CounterV1 SUFFIX)
	set_target_properties(${Library} PROPERTIES
		PREFIX "" SUFFIX "${PP_MODULE_SUFFIX}" LIBRARY_OUTPUT_DIRECTORY "${PP_TEST_GAME_MODULE_DIR}")
	PP_ApplyCompileOptions(${Library})
	add_dependencies(PolygonPounderTests ${Library})
endforeach()
target_compile_definitions(PolygonPounderTests PRIVATE PP_TEST_GAME_MODULE_DIR="${PP_TEST_GAME_MODULE_DIR}")

if (PP_WITH_GRAPHICS)
	include(${PROJECT_SOURCE_DIR}/cmake/PPShaders.cmake)
	file(GLOB PP_GRAPHICS_TEST_SOURCES CONFIGURE_DEPENDS Graphics/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_GRAPHICS_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Graphics)
	PP_CompileShaders(PolygonPounderTests
		OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/Shaders
		SOURCES Shaders/Triangle.vert Shaders/Triangle.frag)
endif()

if (PP_WITH_EDITOR)
	file(GLOB PP_UI_TEST_SOURCES CONFIGURE_DEPENDS Ui/*.cpp Editor/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_UI_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Editor)
	# Materials are compiled for real.
	target_compile_definitions(PolygonPounderTests PRIVATE PP_SHADER_COMPILER="${PP_GLSLANG_VALIDATOR}")
endif()

if (PP_WITH_PHYSICS)
	file(GLOB PP_PHYSICS_TEST_SOURCES CONFIGURE_DEPENDS Physics/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_PHYSICS_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Physics)
endif()

if (PP_WITH_NAVIGATION AND PP_WITH_PHYSICS)
	# The nav mesh is made from colliders as physics has them.
	file(GLOB PP_NAVIGATION_TEST_SOURCES CONFIGURE_DEPENDS Navigation/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_NAVIGATION_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Navigation)
endif()

if (PP_WITH_AUDIO)
	file(GLOB PP_AUDIO_TEST_SOURCES CONFIGURE_DEPENDS Audio/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_AUDIO_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Audio)
endif()

# ufbx comes with models that other programs saved, and it can work out what their animations do to them: what the
# importers of models and animations are compared with.
target_link_libraries(PolygonPounderTests PRIVATE PolygonPounderUfbx)
target_compile_definitions(PolygonPounderTests PRIVATE PP_UFBX_DATA_DIR="${ufbx_SOURCE_DIR}/data")

# Binary assets used by the tests (sound files and the like) live in Tests/Data.
target_compile_definitions(PolygonPounderTests PRIVATE PP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data")

PP_ApplyCompileOptions(PolygonPounderTests)
PP_AddSanitizerDefaults(PolygonPounderTests)

# Each test case's time is printed after it (and so shown when ctest reports a failure or a timeout): the last one names
# where a run that never ends got stuck.
add_test(NAME PolygonPounderTests COMMAND PolygonPounderTests --duration=true)

if (PP_WITH_SCRIPTING)
	# Scripting tests run in their own executable: the .NET runtime starts once per process and never unloads, so
	# keeping it out of the main test binary keeps every other test independent of it.
	# The test game's binding generator, built as a game builds its own, writes C# classes for the test game's
	# components (Scripting/TestGameTypes.h) into the test scripts.
	add_executable(PolygonPounderTestBindGen BindGen/TestBindGen.cpp Scripting/TestGameTypes.cpp)
	target_include_directories(PolygonPounderTestBindGen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Scripting)
	target_link_libraries(PolygonPounderTestBindGen PRIVATE PolygonPounder::Scripting)
	PP_ApplyCompileOptions(PolygonPounderTestBindGen)
	PP_CopyRuntimeDlls(PolygonPounderTestBindGen)
	set(PP_TEST_GAME_BINDINGS_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated")
	set(PP_TEST_GAME_BINDINGS "${PP_TEST_GAME_BINDINGS_DIR}/TestGameComponents.g.cs")
	PP_AddScriptBindings(PolygonPounderTestGameBindings
		GENERATOR PolygonPounderTestBindGen
		NAMESPACE TestGame
		OUTPUT "${PP_TEST_GAME_BINDINGS}")

	file(GLOB_RECURSE PP_TEST_SCRIPT_SOURCES CONFIGURE_DEPENDS Scripts/*.cs)
	PP_AddDotNetProject(PolygonPounderTestScripts
		PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/PolygonPounder.TestScripts.csproj"
		OUTPUT_DIR "${PP_MANAGED_OUTPUT_DIR}/TestScripts"
		SOURCES ${PP_TEST_SCRIPT_SOURCES}
		DEPENDS PolygonPounderManaged "${PP_TEST_GAME_BINDINGS}"
		PROPERTIES "PPEngineAssembly=${PP_MANAGED_OUTPUT_DIR}/PolygonPounder.Scripting.dll"
			"PPGeneratedDir=${PP_TEST_GAME_BINDINGS_DIR}")

	# Two versions of one assembly, which the hot reload tests swap while it is loaded.
	foreach (Version V1 V2)
		file(GLOB PP_RELOAD_SCRIPT_SOURCES_${Version} CONFIGURE_DEPENDS ReloadScripts/${Version}/*.cs)
		PP_AddDotNetProject(PolygonPounderReloadScripts${Version}
			PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/ReloadScripts/${Version}/PolygonPounder.ReloadScripts.${Version}.csproj"
			OUTPUT_DIR "${PP_MANAGED_OUTPUT_DIR}/ReloadScripts/${Version}"
			SOURCES ${PP_RELOAD_SCRIPT_SOURCES_${Version}}
			DEPENDS PolygonPounderManaged
			PROPERTIES "PPEngineAssembly=${PP_MANAGED_OUTPUT_DIR}/PolygonPounder.Scripting.dll")
	endforeach()

	file(GLOB PP_SCRIPTING_TEST_SOURCES CONFIGURE_DEPENDS Scripting/*.cpp)
	add_executable(PolygonPounderScriptingTests ${PP_SCRIPTING_TEST_SOURCES})
	target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::Scripting doctest::doctest)
	target_compile_definitions(PolygonPounderScriptingTests PRIVATE
		PP_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Data"
		PP_MANAGED_DIR="${PP_MANAGED_OUTPUT_DIR}"
		PP_DOTNET_EXECUTABLE="${PP_DOTNET_EXECUTABLE}"
		PP_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/Samples"
		PP_TEST_SCRIPTS_ASSEMBLY="${PP_MANAGED_OUTPUT_DIR}/TestScripts/PolygonPounder.TestScripts.dll"
		PP_RELOAD_SCRIPTS_V1_DIR="${PP_MANAGED_OUTPUT_DIR}/ReloadScripts/V1"
		PP_RELOAD_SCRIPTS_V2_DIR="${PP_MANAGED_OUTPUT_DIR}/ReloadScripts/V2")
	add_dependencies(PolygonPounderScriptingTests
		PolygonPounderManaged PolygonPounderTestScripts PolygonPounderReloadScriptsV1 PolygonPounderReloadScriptsV2)
	if (PP_WITH_PHYSICS)
		# Physics from scripts is tested against the real physics world.
		target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::Physics)
		target_compile_definitions(PolygonPounderScriptingTests PRIVATE PP_TEST_WITH_PHYSICS=1)
	endif()
	if (PP_WITH_NAVIGATION AND PP_WITH_PHYSICS)
		target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::Navigation)
		target_compile_definitions(PolygonPounderScriptingTests PRIVATE PP_TEST_WITH_NAVIGATION=1)
	endif()
	if (PP_WITH_AUDIO)
		# Audio from scripts is tested against the real audio engine, mixed manually.
		target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::Audio)
		target_compile_definitions(PolygonPounderScriptingTests PRIVATE PP_TEST_WITH_AUDIO=1)
	endif()
	if (PP_WITH_GRAPHICS)
		# Games as exported games run them: FGame in process, and the Player executable as a child process.
		file(GLOB PP_SCRIPTING_RUNTIME_TEST_SOURCES CONFIGURE_DEPENDS Scripting/Runtime/*.cpp)
		target_sources(PolygonPounderScriptingTests PRIVATE ${PP_SCRIPTING_RUNTIME_TEST_SOURCES})
		target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::Runtime)
		target_compile_definitions(PolygonPounderScriptingTests PRIVATE PP_PLAYER_EXECUTABLE="$<TARGET_FILE:Player>")
		add_dependencies(PolygonPounderScriptingTests Player)
	endif()
	if (PP_WITH_EDITOR)
		# Games made end to end through the editor's agent API, in the editor the app runs (EditorHost), from the
		# samples' scripts and agent commands.
		file(GLOB PP_SCRIPTING_EDITOR_TEST_SOURCES CONFIGURE_DEPENDS Scripting/Editor/*.cpp)
		target_sources(PolygonPounderScriptingTests PRIVATE ${PP_SCRIPTING_EDITOR_TEST_SOURCES})
		target_link_libraries(PolygonPounderScriptingTests PRIVATE PolygonPounder::EditorHost)
		target_compile_definitions(PolygonPounderScriptingTests PRIVATE
			PP_GAME_BUILD_FILE="$<TARGET_FILE_DIR:PolygonPounderHeaderTool>/GameBuild.json"
			PP_TEST_GAMES_DIR="${CMAKE_CURRENT_BINARY_DIR}/Games")
	endif()
	PP_ApplyCompileOptions(PolygonPounderScriptingTests)
	PP_AddSanitizerDefaults(PolygonPounderScriptingTests)
	PP_CopyRuntimeDlls(PolygonPounderScriptingTests)
	add_test(NAME PolygonPounderScriptingTests COMMAND PolygonPounderScriptingTests --duration=true)
endif()
