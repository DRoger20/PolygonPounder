# C++ gameplay code: the code behind UCLASSes, and game modules.
#
# The engine's build includes this file, and so does the build of every game with C++ code, through the
# PolygonPounder.cmake that the engine's build writes next to the Editor (see PolygonPounder.cmake.in). In both,
# PolygonPounder::HeaderTool is the header tool and PolygonPounder::Gameplay the library game code links.

# PP_GenerateClasses(<target> MODULE <name> SOURCE_DIR <dir> OUTPUT_DIR <dir> [INCLUDE_PREFIX <text>] [GAME])
#
# Adds the code behind the UCLASSes in the headers under SOURCE_DIR to a target. OUTPUT_DIR gets <name>.gen.cpp and a
# <Header>.generated.h for every header; the caller makes it, or the folder INCLUDE_PREFIX is relative to, an include
# directory. GAME also generates the functions by which a program loads the module.
function(PP_GenerateClasses Target)
	cmake_parse_arguments(PARSE_ARGV 1 Arg "GAME" "MODULE;SOURCE_DIR;OUTPUT_DIR;INCLUDE_PREFIX" "")
	file(GLOB_RECURSE Headers CONFIGURE_DEPENDS "${Arg_SOURCE_DIR}/*.h")
	set(Outputs "${Arg_OUTPUT_DIR}/${Arg_MODULE}.gen.cpp")
	foreach (Header IN LISTS Headers)
		get_filename_component(HeaderName "${Header}" NAME_WLE)
		list(APPEND Outputs "${Arg_OUTPUT_DIR}/${HeaderName}.generated.h")
	endforeach()
	list(REMOVE_DUPLICATES Outputs)
	set(Options "")
	if (Arg_INCLUDE_PREFIX)
		list(APPEND Options --include-prefix "${Arg_INCLUDE_PREFIX}")
	endif()
	if (Arg_GAME)
		list(APPEND Options --game)
	endif()
	# The tool leaves files alone that would stay the same, so a stamp says when it last ran.
	set(Stamp "${Arg_OUTPUT_DIR}/${Arg_MODULE}.stamp")
	add_custom_command(
		OUTPUT "${Stamp}"
		BYPRODUCTS ${Outputs}
		COMMAND PolygonPounder::HeaderTool --module "${Arg_MODULE}" --source "${Arg_SOURCE_DIR}"
			--output "${Arg_OUTPUT_DIR}" ${Options}
		COMMAND "${CMAKE_COMMAND}" -E touch "${Stamp}"
		DEPENDS ${Headers} PolygonPounder::HeaderTool
		COMMENT "Reading the classes of ${Arg_MODULE}"
		VERBATIM)
	add_custom_target(${Target}Classes DEPENDS "${Stamp}")
	add_dependencies(${Target} ${Target}Classes)
	set_source_files_properties(${Outputs} PROPERTIES GENERATED TRUE)
	target_sources(${Target} PRIVATE "${Arg_OUTPUT_DIR}/${Arg_MODULE}.gen.cpp")
endfunction()

# Warns if a game is where MSBuild does not look at headers: it takes everything in the user's AppData folders, which have
# the temporary files, for files that never matter, and so misses that code has to be compiled again.
function(PP_CheckMSBuildTracksHeaders SourceDir)
	if (NOT CMAKE_GENERATOR MATCHES "^Visual Studio")
		return()
	endif()
	string(TOLOWER "${SourceDir}" Source)
	foreach (Variable IN ITEMS LOCALAPPDATA APPDATA)
		file(TO_CMAKE_PATH "$ENV{${Variable}}" Folder)
		string(TOLOWER "${Folder}" Folder)
		if (Folder)
			cmake_path(IS_PREFIX Folder "${Source}" NORMALIZE IsInside)
			if (IsInside)
				message(WARNING "Changes to headers go unnoticed while the project is in the AppData folder: move it "
					"somewhere else")
				return()
			endif()
		endif()
	endforeach()
endfunction()

# PP_AddGameModule(<name> SOURCE_DIR <dir> [OUTPUT_DIR <dir>])
#
# Builds the C++ code of a game, every .cpp file under SOURCE_DIR, into the library <name>.dll, .so or .dylib, which the
# editor and the Player load. It ends up in OUTPUT_DIR: "Binaries" next to the CMakeLists.txt unless given. <name> is
# also the target, for target_link_libraries and the like.
function(PP_AddGameModule Name)
	cmake_parse_arguments(PARSE_ARGV 1 Arg "" "SOURCE_DIR;OUTPUT_DIR" "")
	get_filename_component(SourceDir "${Arg_SOURCE_DIR}" ABSOLUTE)
	PP_CheckMSBuildTracksHeaders("${SourceDir}")
	if (NOT Arg_OUTPUT_DIR)
		set(Arg_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Binaries")
	endif()
	file(GLOB_RECURSE Sources CONFIGURE_DEPENDS "${SourceDir}/*.cpp" "${SourceDir}/*.h")
	add_library(${Name} MODULE ${Sources})
	set(GeneratedDir "${CMAKE_CURRENT_BINARY_DIR}/Generated/${Name}")
	PP_GenerateClasses(${Name} MODULE ${Name} SOURCE_DIR "${SourceDir}" OUTPUT_DIR "${GeneratedDir}" GAME)
	target_include_directories(${Name} PRIVATE "${SourceDir}" "${GeneratedDir}")
	target_link_libraries(${Name} PRIVATE PolygonPounder::Gameplay)
	target_compile_features(${Name} PRIVATE cxx_std_20)
	if (WIN32)
		set(Suffix ".dll")
	elseif (APPLE)
		set(Suffix ".dylib")
	else()
		set(Suffix ".so")
	endif()
	# Only what the engine looks for is visible from outside: the module has its own copy of engine code, which must not
	# mix with the program's.
	set_target_properties(${Name} PROPERTIES
		PREFIX ""
		SUFFIX "${Suffix}"
		CXX_EXTENSIONS OFF
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON)
	if (MSVC)
		target_compile_options(${Name} PRIVATE /W4 /permissive- /utf-8)
		if (CMAKE_GENERATOR MATCHES "^Visual Studio")
			# Several files at once, which the other generators do by themselves.
			target_compile_options(${Name} PRIVATE /MP)
		endif()
	else()
		target_compile_options(${Name} PRIVATE -Wall -Wextra)
		if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
			# Symbols that are unique in the process would keep the module from being unloaded.
			target_compile_options(${Name} PRIVATE -fno-gnu-unique)
		endif()
		# The engine's static libraries are compiled with default visibility, so without this the module would export
		# their symbols too, and the system would bind weak ones (templates, inline functions) of the program and the
		# module to one copy: the module's code would use the program's statics, or the program the module's.
		if (APPLE)
			target_link_options(${Name} PRIVATE
				"LINKER:-exported_symbol,_PolygonPounderModuleBuildId"
				"LINKER:-exported_symbol,_PolygonPounderModuleStart")
		else()
			set(ExportsFile "${CMAKE_CURRENT_BINARY_DIR}/${Name}Exports.map")
			file(WRITE "${ExportsFile}"
				"{\n\tglobal:\n\t\tPolygonPounderModuleBuildId;\n\t\tPolygonPounderModuleStart;\n\tlocal:\n\t\t*;\n};\n")
			target_link_options(${Name} PRIVATE "LINKER:--version-script=${ExportsFile}")
			set_property(TARGET ${Name} APPEND PROPERTY LINK_DEPENDS "${ExportsFile}")
		endif()
		if (PP_ENABLE_SANITIZERS)
			target_compile_options(${Name} PRIVATE ${PP_SANITIZER_COMPILE_OPTIONS})
			target_link_options(${Name} PRIVATE -fsanitize=address,undefined)
		elseif (NOT APPLE AND NOT WIN32)
			# Missing functions are the build's problem, not the player's. (The sanitizers' own are the program's.)
			target_link_options(${Name} PRIVATE -Wl,--no-undefined)
		endif()
	endif()
	# Copied at every build, not only after linking: another build of the engine may have written the file since.
	add_custom_target(${Name}Output ALL
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${Arg_OUTPUT_DIR}"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${Name}>" "${Arg_OUTPUT_DIR}"
		COMMENT "Updating ${Name}${Suffix}"
		VERBATIM)
	add_dependencies(${Name}Output ${Name})
endfunction()
