# Compiles GLSL shaders to SPIR-V and embeds them as C arrays so no shader files need to be shipped or located
# at run time.
#
#   PP_CompileShaders(<target> OUTPUT_DIR <dir> SOURCES <a.vert> <b.frag> ... [INCLUDES <c.glsl> ...])
#
# INCLUDES are the files the sources #include: every shader is compiled again when one of them changes.
# For Foo.vert this generates <dir>/Foo_vert.spv.h defining `const uint32_t Foo_vert_spv[]`. The generated
# directory is added to the target's include path; reference the headers as "Foo_vert.spv.h".
find_program(PP_GLSLANG_VALIDATOR glslangValidator HINTS $ENV{VULKAN_SDK}/bin $ENV{VULKAN_SDK}/Bin)

function(PP_CompileShaders Target)
	cmake_parse_arguments(ARG "" "OUTPUT_DIR" "SOURCES;INCLUDES" ${ARGN})
	if (NOT PP_GLSLANG_VALIDATOR)
		message(FATAL_ERROR "glslangValidator not found. Install the Vulkan SDK or glslang-tools.")
	endif()

	set(GeneratedHeaders)
	foreach(Source IN LISTS ARG_SOURCES)
		get_filename_component(Name ${Source} NAME)
		string(REPLACE "." "_" Variable ${Name})
		set(Output ${ARG_OUTPUT_DIR}/${Variable}.spv.h)
		add_custom_command(
			OUTPUT ${Output}
			COMMAND ${CMAKE_COMMAND} -E make_directory ${ARG_OUTPUT_DIR}
			COMMAND ${PP_GLSLANG_VALIDATOR} -V --target-env vulkan1.2 --vn ${Variable}_spv -o ${Output} ${Source}
			DEPENDS ${Source} ${ARG_INCLUDES}
			WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
			COMMENT "Compiling shader ${Name}"
			VERBATIM)
		list(APPEND GeneratedHeaders ${Output})
	endforeach()

	target_sources(${Target} PRIVATE ${GeneratedHeaders})
	target_include_directories(${Target} PRIVATE ${ARG_OUTPUT_DIR})
endfunction()
