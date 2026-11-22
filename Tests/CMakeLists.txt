FetchContent_Declare(doctest
	GIT_REPOSITORY https://github.com/doctest/doctest.git
	GIT_TAG v2.4.11
	GIT_SHALLOW TRUE
	SYSTEM)
FetchContent_MakeAvailable(doctest)

file(GLOB_RECURSE PP_TEST_SOURCES CONFIGURE_DEPENDS *.cpp)

add_executable(PolygonPounderTests ${PP_TEST_SOURCES})
target_link_libraries(PolygonPounderTests PRIVATE PolygonPounder::Core PolygonPounder::Platform doctest::doctest)
PP_ApplyCompileOptions(PolygonPounderTests)

add_test(NAME PolygonPounderTests COMMAND PolygonPounderTests)
