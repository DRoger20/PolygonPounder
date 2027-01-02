file(GLOB_RECURSE PP_CORE_SOURCES CONFIGURE_DEPENDS Source/Core/*.cpp)
file(GLOB_RECURSE PP_CORE_HEADERS CONFIGURE_DEPENDS Source/Core/*.h)

add_library(PolygonPounderCore STATIC ${PP_CORE_SOURCES} ${PP_CORE_HEADERS})
add_library(PolygonPounder::Core ALIAS PolygonPounderCore)

target_include_directories(PolygonPounderCore PUBLIC Source)
target_link_libraries(PolygonPounderCore PUBLIC glm::glm nlohmann_json::nlohmann_json)
target_include_directories(PolygonPounderCore SYSTEM PRIVATE ${stb_SOURCE_DIR})
# ufbx is third party C code: compiled on its own, with its header marked as a system header so the engine's strict
# warning flags do not apply to it. Only Core's readers of models and animations use it (ModelScene.h).
add_library(PolygonPounderUfbx STATIC ${ufbx_SOURCE_DIR}/ufbx.c)
target_include_directories(PolygonPounderUfbx SYSTEM PUBLIC ${ufbx_SOURCE_DIR})
if (UNIX)
	target_link_libraries(PolygonPounderUfbx PRIVATE m)
endif()
target_link_libraries(PolygonPounderCore PRIVATE PolygonPounderUfbx meshoptimizer)
target_compile_definitions(PolygonPounderCore PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
PP_ApplyCompileOptions(PolygonPounderCore)
# The engine's font (GetDefaultFontData), Roboto Medium (Apache License 2.0, Content/Fonts/LICENSE.txt): text needs no
# font file at run time, and the editor uses it too.
PP_EmbedFile(PolygonPounderCore
	INPUT "${CMAKE_CURRENT_SOURCE_DIR}/Content/Fonts/Roboto-Medium.ttf"
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Generated/DefaultFont/DefaultFontData.h"
	VARIABLE DefaultFontData)

file(GLOB_RECURSE PP_PLATFORM_SOURCES CONFIGURE_DEPENDS Source/Platform/*.cpp)
file(GLOB_RECURSE PP_PLATFORM_HEADERS CONFIGURE_DEPENDS Source/Platform/*.h)

add_library(PolygonPounderPlatform STATIC ${PP_PLATFORM_SOURCES} ${PP_PLATFORM_HEADERS})
add_library(PolygonPounder::Platform ALIAS PolygonPounderPlatform)

target_link_libraries(PolygonPounderPlatform PUBLIC PolygonPounder::Core glfw ${CMAKE_DL_LIBS})
# Rendering goes through Vulkan, so GLFW must not pull in any OpenGL headers.
target_compile_definitions(PolygonPounderPlatform PUBLIC GLFW_INCLUDE_NONE)
PP_ApplyCompileOptions(PolygonPounderPlatform)

if (PP_HEADLESS_PLATFORM)
	target_compile_definitions(PolygonPounderPlatform PRIVATE PP_HEADLESS_PLATFORM=1)
endif()

# The header tool writes the code behind UCLASS and UPROPERTY, for the engine's own gameplay classes and for games.
file(GLOB_RECURSE PP_HEADER_TOOL_SOURCES CONFIGURE_DEPENDS Source/HeaderTool/*.cpp)
file(GLOB_RECURSE PP_HEADER_TOOL_HEADERS CONFIGURE_DEPENDS Source/HeaderTool/*.h)
add_library(PolygonPounderHeaderToolLib STATIC ${PP_HEADER_TOOL_SOURCES} ${PP_HEADER_TOOL_HEADERS})
target_link_libraries(PolygonPounderHeaderToolLib PUBLIC PolygonPounder::Core)
PP_ApplyCompileOptions(PolygonPounderHeaderToolLib)
add_executable(PolygonPounderHeaderTool Tools/HeaderTool/Main.cpp)
add_executable(PolygonPounder::HeaderTool ALIAS PolygonPounderHeaderTool)
target_link_libraries(PolygonPounderHeaderTool PRIVATE PolygonPounderHeaderToolLib)
PP_ApplyCompileOptions(PolygonPounderHeaderTool)

# C++ gameplay code: actors, their components and the world, and the loading of game modules, which link this library
# too (cmake/PPGameModule.cmake).
file(GLOB_RECURSE PP_GAMEPLAY_SOURCES CONFIGURE_DEPENDS Source/Gameplay/*.cpp)
file(GLOB_RECURSE PP_GAMEPLAY_HEADERS CONFIGURE_DEPENDS Source/Gameplay/*.h)
add_library(PolygonPounderGameplay STATIC ${PP_GAMEPLAY_SOURCES} ${PP_GAMEPLAY_HEADERS})
add_library(PolygonPounder::Gameplay ALIAS PolygonPounderGameplay)
set(PP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated")
PP_GenerateClasses(PolygonPounderGameplay
	MODULE Gameplay
	SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Source/Gameplay"
	OUTPUT_DIR "${PP_GENERATED_DIR}/Gameplay"
	INCLUDE_PREFIX "Gameplay/")
target_include_directories(PolygonPounderGameplay PUBLIC "${PP_GENERATED_DIR}")
target_link_libraries(PolygonPounderGameplay PUBLIC PolygonPounder::Core PolygonPounder::Platform)
PP_ApplyCompileOptions(PolygonPounderGameplay)

# The id by which programs refuse modules built with another engine (Gameplay/EngineBuildId.h): everything that modules
# share with them goes into it.
set(PP_BUILD_ID_SOURCES
	${PP_CORE_SOURCES} ${PP_CORE_HEADERS} ${PP_PLATFORM_SOURCES} ${PP_PLATFORM_HEADERS}
	${PP_GAMEPLAY_SOURCES} ${PP_GAMEPLAY_HEADERS} ${PP_HEADER_TOOL_SOURCES} ${PP_HEADER_TOOL_HEADERS}
	"${PROJECT_SOURCE_DIR}/CMakeLists.txt" "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
	"${PROJECT_SOURCE_DIR}/cmake/PPGameModule.cmake" "${PROJECT_SOURCE_DIR}/cmake/PPSanitizers.cmake")
set(PP_BUILD_ID_LIST "${CMAKE_CURRENT_BINARY_DIR}/EngineBuildIdSources.txt")
string(REPLACE ";" "\n" PP_BUILD_ID_LINES "${PP_BUILD_ID_SOURCES}")
file(CONFIGURE OUTPUT "${PP_BUILD_ID_LIST}" CONTENT "${PP_BUILD_ID_LINES}\n" @ONLY)
set(PP_BUILD_ID_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/EngineBuildId.cpp")
set(PP_BUILD_ID_STAMP "${CMAKE_CURRENT_BINARY_DIR}/EngineBuildId.stamp")
add_custom_command(
	OUTPUT "${PP_BUILD_ID_STAMP}"
	BYPRODUCTS "${PP_BUILD_ID_SOURCE}"
	COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${PP_BUILD_ID_SOURCE}" "-DSOURCES=${PP_BUILD_ID_LIST}"
		"-DSETTINGS=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} $<CONFIG> ${PP_ENABLE_SANITIZERS}"
		-P "${PROJECT_SOURCE_DIR}/cmake/PPEngineBuildId.cmake"
	COMMAND "${CMAKE_COMMAND}" -E touch "${PP_BUILD_ID_STAMP}"
	DEPENDS ${PP_BUILD_ID_SOURCES} "${PP_BUILD_ID_LIST}" "${PROJECT_SOURCE_DIR}/cmake/PPEngineBuildId.cmake"
	COMMENT "Identifying this build of the engine"
	VERBATIM)
add_custom_target(PolygonPounderBuildId DEPENDS "${PP_BUILD_ID_STAMP}")
add_dependencies(PolygonPounderGameplay PolygonPounderBuildId)
set_source_files_properties("${PP_BUILD_ID_SOURCE}" PROPERTIES GENERATED TRUE)
target_sources(PolygonPounderGameplay PRIVATE "${PP_BUILD_ID_SOURCE}")

# How games with C++ code are compiled against this build.
include("${PROJECT_SOURCE_DIR}/cmake/PPGameBuild.cmake")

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
		SOURCES Shaders/Mesh.vert Shaders/Mesh.frag Shaders/Landscape.frag Shaders/Fullscreen.vert Shaders/Tonemap.frag Shaders/TonemapResolve.frag Shaders/DepthResolve.frag Shaders/Sky.frag Shaders/Silhouette.vert Shaders/Surface.vert Shaders/AlphaTest.frag Shaders/SSAO.frag Shaders/SSAOBlur.frag Shaders/Pick.frag Shaders/OutlineMask.frag Shaders/Outline.frag Shaders/Overlay.vert Shaders/Overlay.frag Shaders/Particle.vert Shaders/Particle.frag Shaders/ParticleMultisampled.frag Shaders/Ribbon.vert Shaders/Skinning.comp Shaders/Widget.vert Shaders/Widget.frag
		INCLUDES Shaders/Alpha.glsl Shaders/Coverage.glsl Shaders/Fog.glsl Shaders/Lighting.glsl Shaders/LocalLights.glsl Shaders/NormalMap.glsl Shaders/Object.glsl Shaders/Particle.glsl Shaders/ParticleLight.glsl Shaders/Quad.glsl Shaders/Sampling.glsl Shaders/ShadowMap.glsl Shaders/Tonemap.glsl Shaders/View.glsl Shaders/WorldDirections.glsl)
	# What the editor makes the shaders of materials from: the text of those that all of them include.
	foreach (Name Coverage Fog Lighting LocalLights MaterialAlpha MaterialColor MaterialNodes NormalMap Object Sampling ShadowMap View)
		PP_EmbedFile(PolygonPounderGraphics
			INPUT "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${Name}.glsl"
			OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Generated/MaterialIncludes/${Name}Glsl.h"
			VARIABLE ${Name}Glsl)
	endforeach()
endif()

if (PP_WITH_GRAPHICS)
	# The runtime: a project's game as exported games run it (FGame), and the play session systems the editor's play
	# mode shares with it. The optional modules are private, with their definitions, so its headers never change shape.
	file(GLOB_RECURSE PP_RUNTIME_SOURCES CONFIGURE_DEPENDS Source/Runtime/*.cpp)
	file(GLOB_RECURSE PP_RUNTIME_HEADERS CONFIGURE_DEPENDS Source/Runtime/*.h)
	add_library(PolygonPounderRuntime STATIC ${PP_RUNTIME_SOURCES} ${PP_RUNTIME_HEADERS})
	add_library(PolygonPounder::Runtime ALIAS PolygonPounderRuntime)
	target_link_libraries(PolygonPounderRuntime PUBLIC
		PolygonPounder::Graphics PolygonPounder::Gameplay PolygonPounder::Platform)
	if (PP_WITH_PHYSICS)
		target_link_libraries(PolygonPounderRuntime PRIVATE PolygonPounder::Physics)
		target_compile_definitions(PolygonPounderRuntime PRIVATE PP_RUNTIME_WITH_PHYSICS=1)
	endif()
	if (PP_WITH_NAVIGATION AND PP_WITH_PHYSICS)
		# The nav mesh is made from the shapes that colliders have in physics.
		target_link_libraries(PolygonPounderRuntime PRIVATE PolygonPounder::Navigation)
		target_compile_definitions(PolygonPounderRuntime PRIVATE PP_RUNTIME_WITH_NAVIGATION=1)
	endif()
	if (PP_WITH_AUDIO)
		target_link_libraries(PolygonPounderRuntime PRIVATE PolygonPounder::Audio)
		target_compile_definitions(PolygonPounderRuntime PRIVATE PP_RUNTIME_WITH_AUDIO=1)
	endif()
	if (PP_WITH_SCRIPTING)
		target_link_libraries(PolygonPounderRuntime PRIVATE PolygonPounder::Scripting)
		target_compile_definitions(PolygonPounderRuntime PRIVATE PP_RUNTIME_WITH_SCRIPTING=1)
	endif()
	PP_ApplyCompileOptions(PolygonPounderRuntime)

	# The player runs a game; its folder (the executable, the libraries it loads and the Managed folder) is what a game
	# export copies, so it gets a folder of its own.
	add_executable(Player Tools/Player/Main.cpp)
	target_link_libraries(Player PRIVATE PolygonPounder::Runtime)
	set_target_properties(Player PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Player")
	if (WIN32)
		# A windowed application, so games open no console window; main stays the entry point, and the player attaches
		# the terminal it is started from, if any (AttachParentConsole).
		set_target_properties(Player PROPERTIES WIN32_EXECUTABLE TRUE)
		if (MSVC)
			target_link_options(Player PRIVATE /ENTRY:mainCRTStartup)
		endif()
	endif()
	PP_CopyCompilerRuntime(Player)
	PP_AddLicenses(Player)
	if (APPLE)
		PP_CopyVulkan(Player)
	endif()
	if (PP_WITH_SCRIPTING)
		PP_CopyRuntimeDlls(Player)
		PP_CopyEngineAssembly(Player)
	endif()
	PP_ApplyCompileOptions(Player)
	PP_AddSanitizerDefaults(Player)
endif()

if (PP_WITH_EDITOR)
	# Dear ImGui, compiled as third party code: the core and the GLFW platform backend (the renderer is the engine's
	# own, in the Ui module). Its headers are SYSTEM headers so engine warnings do not apply to them.
	add_library(PolygonPounderImGui STATIC
		${imgui_SOURCE_DIR}/imgui.cpp
		${imgui_SOURCE_DIR}/imgui_demo.cpp
		${imgui_SOURCE_DIR}/imgui_draw.cpp
		${imgui_SOURCE_DIR}/imgui_tables.cpp
		${imgui_SOURCE_DIR}/imgui_widgets.cpp
		${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp)
	target_include_directories(PolygonPounderImGui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
	target_link_libraries(PolygonPounderImGui PUBLIC glfw)
	target_compile_definitions(PolygonPounderImGui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS GLFW_INCLUDE_NONE)
	# Without a window ImGui keeps its clipboard in memory, so offscreen UI (tests) never touches the system one; the
	# GLFW backend installs the real clipboard for windows.
	target_compile_definitions(PolygonPounderImGui PRIVATE IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS)

	file(GLOB_RECURSE PP_UI_SOURCES CONFIGURE_DEPENDS Source/Ui/*.cpp)
	file(GLOB_RECURSE PP_UI_HEADERS CONFIGURE_DEPENDS Source/Ui/*.h)
	add_library(PolygonPounderUi STATIC ${PP_UI_SOURCES} ${PP_UI_HEADERS})
	add_library(PolygonPounder::Ui ALIAS PolygonPounderUi)
	target_link_libraries(PolygonPounderUi PUBLIC PolygonPounder::Graphics PolygonPounderImGui PRIVATE nfd::nfd)
	# FileDialog.cpp passes dialogs their parent window through GLFW's native access, for the window systems GLFW was
	# built with (a headless GLFW has none, and Wayland parents are not supported by the dialogs as configured).
	if (UNIX AND NOT APPLE AND GLFW_BUILD_X11)
		target_compile_definitions(PolygonPounderUi PRIVATE PP_UI_GLFW_X11=1)
	endif()
	PP_ApplyCompileOptions(PolygonPounderUi)
	PP_CompileShaders(PolygonPounderUi
		OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/Shaders
		SOURCES Shaders/ImGui.vert Shaders/ImGui.frag)

	# The scene editor: a library (session, camera, panels, FEditor) that tests drive headless, and the app around it.
	file(GLOB_RECURSE PP_EDITOR_SOURCES CONFIGURE_DEPENDS Source/Editor/*.cpp)
	file(GLOB_RECURSE PP_EDITOR_HEADERS CONFIGURE_DEPENDS Source/Editor/*.h)
	add_library(PolygonPounderEditor STATIC ${PP_EDITOR_SOURCES} ${PP_EDITOR_HEADERS})
	add_library(PolygonPounder::Editor ALIAS PolygonPounderEditor)
	# ImGuizmo, compiled as third party code against the engine's ImGui.
	add_library(PolygonPounderImGuizmo STATIC ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp)
	target_include_directories(PolygonPounderImGuizmo SYSTEM PUBLIC ${imguizmo_SOURCE_DIR}/src)
	target_link_libraries(PolygonPounderImGuizmo PUBLIC PolygonPounderImGui)

	target_link_libraries(PolygonPounderEditor PUBLIC
		PolygonPounder::Ui PolygonPounder::Gameplay PolygonPounderImGuizmo)
	PP_ApplyCompileOptions(PolygonPounderEditor)

	# The editor with the optional modules the build has for play mode (FEditorInstance), as the app and the end to
	# end tests run it; the editor library itself depends on none of them.
	file(GLOB_RECURSE PP_EDITOR_HOST_SOURCES CONFIGURE_DEPENDS Source/EditorHost/*.cpp)
	file(GLOB_RECURSE PP_EDITOR_HOST_HEADERS CONFIGURE_DEPENDS Source/EditorHost/*.h)
	add_library(PolygonPounderEditorHost STATIC ${PP_EDITOR_HOST_SOURCES} ${PP_EDITOR_HOST_HEADERS})
	add_library(PolygonPounder::EditorHost ALIAS PolygonPounderEditorHost)
	target_link_libraries(PolygonPounderEditorHost PUBLIC PolygonPounder::Editor)
	target_link_libraries(PolygonPounderEditorHost PRIVATE PolygonPounder::Runtime)
	if (PP_WITH_AUDIO)
		target_link_libraries(PolygonPounderEditorHost PRIVATE PolygonPounder::Audio)
		target_compile_definitions(PolygonPounderEditorHost PRIVATE PP_EDITOR_WITH_AUDIO=1)
	endif()
	if (PP_WITH_SCRIPTING)
		target_link_libraries(PolygonPounderEditorHost PRIVATE PolygonPounder::Scripting)
		target_compile_definitions(PolygonPounderEditorHost PRIVATE PP_EDITOR_WITH_SCRIPTING=1)
	endif()
	PP_ApplyCompileOptions(PolygonPounderEditorHost)

	add_executable(Editor Tools/Editor/Main.cpp)
	target_link_libraries(Editor PRIVATE PolygonPounder::EditorHost)
	target_compile_definitions(Editor PRIVATE PP_VERSION="${PROJECT_VERSION}")
	# Games export with the Player app, which the editor finds in the Player folder next to it.
	add_dependencies(Editor Player)
	if (PP_WITH_SCRIPTING)
		PP_CopyRuntimeDlls(Editor)
		PP_CopyEngineAssembly(Editor)
	endif()
	PP_ApplyCompileOptions(Editor)
	PP_AddSanitizerDefaults(Editor)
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

if (PP_WITH_NAVIGATION)
	# Recast and Detour, compiled as third party code. 64 bits for a polygon's id leave no limits to think of for the
	# number of tiles; everything that includes Detour has to know of them.
	file(GLOB PP_RECAST_SOURCES CONFIGURE_DEPENDS
		${recastnavigation_SOURCE_DIR}/Recast/Source/*.cpp ${recastnavigation_SOURCE_DIR}/Detour/Source/*.cpp)
	add_library(PolygonPounderRecast STATIC ${PP_RECAST_SOURCES})
	target_include_directories(PolygonPounderRecast SYSTEM PUBLIC
		${recastnavigation_SOURCE_DIR}/Recast/Include ${recastnavigation_SOURCE_DIR}/Detour/Include)
	target_compile_definitions(PolygonPounderRecast PUBLIC DT_POLYREF64)

	file(GLOB_RECURSE PP_NAVIGATION_SOURCES CONFIGURE_DEPENDS Source/Navigation/*.cpp)
	file(GLOB_RECURSE PP_NAVIGATION_HEADERS CONFIGURE_DEPENDS Source/Navigation/*.h)
	add_library(PolygonPounderNavigation STATIC ${PP_NAVIGATION_SOURCES} ${PP_NAVIGATION_HEADERS})
	add_library(PolygonPounder::Navigation ALIAS PolygonPounderNavigation)
	# Recast is an implementation detail: none of its headers appears in the public interface of this module.
	find_package(Threads REQUIRED)
	target_link_libraries(PolygonPounderNavigation PUBLIC PolygonPounder::Core)
	target_link_libraries(PolygonPounderNavigation PRIVATE PolygonPounderRecast Threads::Threads)
	PP_ApplyCompileOptions(PolygonPounderNavigation)
endif()

if (PP_WITH_AUDIO)
	# miniaudio is third party C code: compiled on its own, with its headers marked as system headers so the engine's
	# strict warning flags do not apply to it.
	add_library(PolygonPounderMiniaudio STATIC ThirdParty/Miniaudio/MiniaudioImpl.c)
	target_include_directories(PolygonPounderMiniaudio SYSTEM PUBLIC ${miniaudio_SOURCE_DIR})
	target_compile_definitions(PolygonPounderMiniaudio PUBLIC
		MA_NO_RESOURCE_MANAGER MA_NO_ENCODING MA_NO_GENERATION MA_NO_NULL)
	find_package(Threads REQUIRED)
	target_link_libraries(PolygonPounderMiniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
	if (APPLE)
		# Link Core Audio directly instead of loading it at runtime, which Apple's notarisation rejects.
		target_compile_definitions(PolygonPounderMiniaudio PUBLIC MA_NO_RUNTIME_LINKING)
		target_link_libraries(PolygonPounderMiniaudio PUBLIC
			"-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
	elseif (UNIX)
		target_link_libraries(PolygonPounderMiniaudio PUBLIC m)
	endif()

	file(GLOB_RECURSE PP_AUDIO_SOURCES CONFIGURE_DEPENDS Source/Audio/*.cpp)
	file(GLOB_RECURSE PP_AUDIO_HEADERS CONFIGURE_DEPENDS Source/Audio/*.h)

	add_library(PolygonPounderAudio STATIC ${PP_AUDIO_SOURCES} ${PP_AUDIO_HEADERS})
	add_library(PolygonPounder::Audio ALIAS PolygonPounderAudio)

	# miniaudio is an implementation detail: no miniaudio header appears in the public interface of this module.
	target_link_libraries(PolygonPounderAudio PUBLIC PolygonPounder::Core)
	target_link_libraries(PolygonPounderAudio PRIVATE PolygonPounderMiniaudio)
	PP_ApplyCompileOptions(PolygonPounderAudio)
endif()

if (PP_WITH_SCRIPTING)
	file(GLOB_RECURSE PP_SCRIPTING_SOURCES CONFIGURE_DEPENDS Source/Scripting/*.cpp)
	file(GLOB_RECURSE PP_SCRIPTING_HEADERS CONFIGURE_DEPENDS Source/Scripting/*.h)

	add_library(PolygonPounderScripting STATIC ${PP_SCRIPTING_SOURCES} ${PP_SCRIPTING_HEADERS})
	add_library(PolygonPounder::Scripting ALIAS PolygonPounderScripting)
	# The hosting headers are an implementation detail: none appears in a public header of this module.
	target_link_libraries(PolygonPounderScripting PUBLIC PolygonPounder::Core PolygonPounder::Platform)
	target_link_libraries(PolygonPounderScripting PRIVATE PolygonPounder::NetHost ${CMAKE_DL_LIBS})
	PP_ApplyCompileOptions(PolygonPounderScripting)

	# Generates the C# component bindings from the engine's reflected types.
	add_executable(PolygonPounderBindGen Tools/BindGen/BindGen.cpp)
	target_link_libraries(PolygonPounderBindGen PRIVATE PolygonPounder::Scripting)
	PP_ApplyCompileOptions(PolygonPounderBindGen)
	PP_CopyRuntimeDlls(PolygonPounderBindGen)

	set(PP_SCRIPT_BINDINGS "${CMAKE_BINARY_DIR}/Managed/Generated/EngineComponents.g.cs")
	add_custom_command(
		OUTPUT "${PP_SCRIPT_BINDINGS}"
		COMMAND PolygonPounderBindGen "${PP_SCRIPT_BINDINGS}"
		DEPENDS PolygonPounderBindGen
		COMMENT "Generating C# component bindings"
		VERBATIM)

	file(GLOB_RECURSE PP_MANAGED_SOURCES CONFIGURE_DEPENDS Managed/PolygonPounder.Scripting/*.cs)
	PP_AddDotNetProject(PolygonPounderManaged
		PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/Managed/PolygonPounder.Scripting/PolygonPounder.Scripting.csproj"
		OUTPUT_DIR "${PP_MANAGED_OUTPUT_DIR}"
		SOURCES ${PP_MANAGED_SOURCES}
		DEPENDS "${PP_SCRIPT_BINDINGS}"
		PROPERTIES "PPGeneratedDir=${CMAKE_BINARY_DIR}/Managed/Generated")
endif()
