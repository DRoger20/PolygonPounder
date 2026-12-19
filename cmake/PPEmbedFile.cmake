# Embeds a file in a program as a C++ array, for data that must not have to be found at run time (the editor's font).
#
#   PP_EmbedFile(<target> INPUT <file> OUTPUT <header> VARIABLE <name>)
#
# Writes <header> at build time, and again whenever the file changes. It defines
# `inline constexpr unsigned char <name>[]` with the file's bytes. The header's folder is added to the target's include
# path, so include it by its file name.
#
# The build step runs this file as a script: cmake -DInput=<file> -DOutput=<header> -DVariable=<name> -P PPEmbedFile.cmake
if (CMAKE_SCRIPT_MODE_FILE)
	file(READ "${Input}" Hex HEX)
	string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," Bytes "${Hex}")
	# Sixteen bytes to a line.
	string(REPEAT "0x[0-9a-f][0-9a-f]," 16 Line)
	string(REGEX REPLACE "(${Line})" "\\1\n" Bytes "${Bytes}")
	get_filename_component(InputName "${Input}" NAME)
	file(WRITE "${Output}" "#pragma once\n\n// ${InputName}, embedded by PP_EmbedFile (cmake/PPEmbedFile.cmake). Do not edit.\n"
		"inline constexpr unsigned char ${Variable}[] = {\n${Bytes}\n};\n")
	return()
endif()

set(PP_EMBED_FILE_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(PP_EmbedFile Target)
	cmake_parse_arguments(PARSE_ARGV 1 Arg "" "INPUT;OUTPUT;VARIABLE" "")
	get_filename_component(OutputDir "${Arg_OUTPUT}" DIRECTORY)
	get_filename_component(InputName "${Arg_INPUT}" NAME)
	add_custom_command(
		OUTPUT "${Arg_OUTPUT}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${OutputDir}"
		COMMAND "${CMAKE_COMMAND}" "-DInput=${Arg_INPUT}" "-DOutput=${Arg_OUTPUT}" "-DVariable=${Arg_VARIABLE}"
			-P "${PP_EMBED_FILE_SCRIPT}"
		DEPENDS "${Arg_INPUT}" "${PP_EMBED_FILE_SCRIPT}"
		COMMENT "Embedding ${InputName}"
		VERBATIM)
	target_sources(${Target} PRIVATE "${Arg_OUTPUT}")
	target_include_directories(${Target} PRIVATE "${OutputDir}")
endfunction()
