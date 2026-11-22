file(GLOB_RECURSE PP_CORE_SOURCES CONFIGURE_DEPENDS Source/Core/*.cpp)
file(GLOB_RECURSE PP_CORE_HEADERS CONFIGURE_DEPENDS Source/Core/*.h)

add_library(PolygonPounderCore STATIC ${PP_CORE_SOURCES} ${PP_CORE_HEADERS})
add_library(PolygonPounder::Core ALIAS PolygonPounderCore)

target_include_directories(PolygonPounderCore PUBLIC Source)
target_link_libraries(PolygonPounderCore PUBLIC glm::glm)
target_compile_definitions(PolygonPounderCore PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
PP_ApplyCompileOptions(PolygonPounderCore)
