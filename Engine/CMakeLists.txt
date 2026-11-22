file(GLOB_RECURSE PP_CORE_SOURCES CONFIGURE_DEPENDS Source/Core/*.cpp)
file(GLOB_RECURSE PP_CORE_HEADERS CONFIGURE_DEPENDS Source/Core/*.h)

add_library(PolygonPounderCore STATIC ${PP_CORE_SOURCES} ${PP_CORE_HEADERS})
add_library(PolygonPounder::Core ALIAS PolygonPounderCore)

target_include_directories(PolygonPounderCore PUBLIC Source)
target_link_libraries(PolygonPounderCore PUBLIC glm::glm)
target_compile_definitions(PolygonPounderCore PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
PP_ApplyCompileOptions(PolygonPounderCore)

file(GLOB_RECURSE PP_PLATFORM_SOURCES CONFIGURE_DEPENDS Source/Platform/*.cpp)
file(GLOB_RECURSE PP_PLATFORM_HEADERS CONFIGURE_DEPENDS Source/Platform/*.h)

add_library(PolygonPounderPlatform STATIC ${PP_PLATFORM_SOURCES} ${PP_PLATFORM_HEADERS})
add_library(PolygonPounder::Platform ALIAS PolygonPounderPlatform)

target_link_libraries(PolygonPounderPlatform PUBLIC PolygonPounder::Core glfw)
# Rendering goes through Vulkan, so GLFW must not pull in any OpenGL headers.
target_compile_definitions(PolygonPounderPlatform PUBLIC GLFW_INCLUDE_NONE)
PP_ApplyCompileOptions(PolygonPounderPlatform)

if (PP_HEADLESS_PLATFORM)
	target_compile_definitions(PolygonPounderPlatform PRIVATE PP_HEADLESS_PLATFORM=1)
endif()
