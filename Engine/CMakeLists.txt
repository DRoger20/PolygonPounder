file(GLOB_RECURSE PP_CORE_SOURCES CONFIGURE_DEPENDS Source/Core/*.cpp)
file(GLOB_RECURSE PP_CORE_HEADERS CONFIGURE_DEPENDS Source/Core/*.h)

add_library(PolygonPounderCore STATIC ${PP_CORE_SOURCES} ${PP_CORE_HEADERS})
add_library(PolygonPounder::Core ALIAS PolygonPounderCore)

target_include_directories(PolygonPounderCore PUBLIC Source)
target_link_libraries(PolygonPounderCore PUBLIC glm::glm)
target_include_directories(PolygonPounderCore SYSTEM PRIVATE ${stb_SOURCE_DIR})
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

if (PP_WITH_GRAPHICS)
	file(GLOB_RECURSE PP_GRAPHICS_SOURCES CONFIGURE_DEPENDS Source/Graphics/*.cpp)
	file(GLOB_RECURSE PP_GRAPHICS_HEADERS CONFIGURE_DEPENDS Source/Graphics/*.h)

	add_library(PolygonPounderGraphics STATIC ${PP_GRAPHICS_SOURCES} ${PP_GRAPHICS_HEADERS})
	add_library(PolygonPounder::Graphics ALIAS PolygonPounderGraphics)

	# nvrhi_vk is the Vulkan backend; nvrhi contains the core library and the validation layer. The Vulkan
	# headers come from the Vulkan-Headers NVRHI fetched, so engine and NVRHI always agree on them.
	target_link_libraries(PolygonPounderGraphics PUBLIC
		PolygonPounder::Platform nvrhi_vk nvrhi Vulkan::Headers ${Vulkan_LIBRARY})
	PP_ApplyCompileOptions(PolygonPounderGraphics)

	include(${PROJECT_SOURCE_DIR}/cmake/PPShaders.cmake)
	PP_CompileShaders(PolygonPounderGraphics
		OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/Shaders
		SOURCES Shaders/Mesh.vert Shaders/Mesh.frag Shaders/Fullscreen.vert Shaders/Tonemap.frag Shaders/Sky.frag Shaders/Shadow.vert Shaders/SSAO.frag Shaders/SSAOBlur.frag)
endif()

if (PP_WITH_PHYSICS)
	file(GLOB_RECURSE PP_PHYSICS_SOURCES CONFIGURE_DEPENDS Source/Physics/*.cpp)
	file(GLOB_RECURSE PP_PHYSICS_HEADERS CONFIGURE_DEPENDS Source/Physics/*.h)

	add_library(PolygonPounderPhysics STATIC ${PP_PHYSICS_SOURCES} ${PP_PHYSICS_HEADERS})
	add_library(PolygonPounder::Physics ALIAS PolygonPounderPhysics)

	# Jolt is an implementation detail: no Jolt header appears in the public interface of this module.
	target_link_libraries(PolygonPounderPhysics PUBLIC PolygonPounder::Core)
	target_link_libraries(PolygonPounderPhysics PRIVATE Jolt)
	PP_ApplyCompileOptions(PolygonPounderPhysics)
endif()
