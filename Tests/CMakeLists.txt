FetchContent_Declare(doctest
	GIT_REPOSITORY https://github.com/doctest/doctest.git
	GIT_TAG v2.4.11
	GIT_SHALLOW TRUE
	SYSTEM)
FetchContent_MakeAvailable(doctest)

file(GLOB PP_TEST_SOURCES CONFIGURE_DEPENDS *.cpp)

add_executable(PolygonPounderTests ${PP_TEST_SOURCES})
target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Core PolygonPounder::Platform doctest::doctest)

if (PP_WITH_GRAPHICS)
	include(${PROJECT_SOURCE_DIR}/cmake/PPShaders.cmake)
	file(GLOB PP_GRAPHICS_TEST_SOURCES CONFIGURE_DEPENDS Graphics/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_GRAPHICS_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Graphics)
	PP_CompileShaders(PolygonPounderTests
		OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/Shaders
		SOURCES Shaders/Triangle.vert Shaders/Triangle.frag)
endif()

if (PP_WITH_PHYSICS)
	file(GLOB PP_PHYSICS_TEST_SOURCES CONFIGURE_DEPENDS Physics/*.cpp)
	target_sources(PolygonPounderTests PRIVATE ${PP_PHYSICS_TEST_SOURCES})
	target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Physics)
endif()

PP_ApplyCompileOptions(PolygonPounderTests)

add_test(NAME PolygonPounderTests COMMAND PolygonPounderTests)
