# .NET support for C# scripting.
#
# Finds the .NET SDK (10 or newer) and its nethost library, which the native script host uses to locate and start
# the runtime, and provides PP_AddDotNetProject to build C# projects as part of the CMake build.
#
# Results:
#   PP_DOTNET_EXECUTABLE   the dotnet command
#   PolygonPounder::NetHost imported static library with the hosting headers (nethost.h, hostfxr.h, ...)

set(PP_DOTNET_MIN_VERSION 10.0)
set(PP_DOTNET_INSTALL_HINT
	"Install the .NET ${PP_DOTNET_MIN_VERSION} SDK (https://dotnet.microsoft.com/download; on Ubuntu 24.04: "
	"sudo apt install dotnet-sdk-10.0), or configure with -DPP_WITH_SCRIPTING=OFF to build without C# scripting.")

find_program(PP_DOTNET_EXECUTABLE dotnet HINTS ENV DOTNET_ROOT)
if (NOT PP_DOTNET_EXECUTABLE)
	message(FATAL_ERROR "C# scripting needs the dotnet command, which was not found. ${PP_DOTNET_INSTALL_HINT}")
endif()

execute_process(COMMAND "${PP_DOTNET_EXECUTABLE}" --version
	OUTPUT_VARIABLE PP_DOTNET_SDK_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE
	RESULT_VARIABLE PP_DOTNET_VERSION_RESULT ERROR_QUIET)
if (NOT PP_DOTNET_VERSION_RESULT EQUAL 0 OR PP_DOTNET_SDK_VERSION VERSION_LESS PP_DOTNET_MIN_VERSION)
	message(FATAL_ERROR
		"C# scripting needs .NET SDK ${PP_DOTNET_MIN_VERSION} or newer, found '${PP_DOTNET_SDK_VERSION}'. "
		"${PP_DOTNET_INSTALL_HINT}")
endif()

# The SDK lives next to the real dotnet executable (often reached through a symlink such as /usr/bin/dotnet).
file(REAL_PATH "${PP_DOTNET_EXECUTABLE}" PP_DOTNET_REAL_EXECUTABLE)
get_filename_component(PP_DOTNET_ROOT "${PP_DOTNET_REAL_EXECUTABLE}" DIRECTORY)

# nethost ships in the app host pack: packs/Microsoft.NETCore.App.Host.<rid>/<version>/runtimes/<rid>/native. The
# runtime identifier varies (linux-x64, win-x64, osx-arm64, or a distribution's own such as ubuntu.24.04-x64), and
# an SDK can carry packs for several architectures (the Windows SDK ships win-x64, win-x86 and win-arm64), so only
# packs whose identifier ends in the target architecture are considered.
if (CMAKE_OSX_ARCHITECTURES)
	set(PP_DOTNET_TARGET_PROCESSOR "${CMAKE_OSX_ARCHITECTURES}")
else()
	set(PP_DOTNET_TARGET_PROCESSOR "${CMAKE_SYSTEM_PROCESSOR}")
endif()
string(TOLOWER "${PP_DOTNET_TARGET_PROCESSOR}" PP_DOTNET_TARGET_PROCESSOR)
if (PP_DOTNET_TARGET_PROCESSOR MATCHES "^(arm64|aarch64)$")
	set(PP_DOTNET_ARCH arm64)
elseif (PP_DOTNET_TARGET_PROCESSOR MATCHES "^(amd64|x86_64|x64)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
	set(PP_DOTNET_ARCH x64)
elseif (PP_DOTNET_TARGET_PROCESSOR MATCHES "^(x86|i[3-6]86|amd64|x86_64)$")
	set(PP_DOTNET_ARCH x86)
else()
	message(FATAL_ERROR "C# scripting does not support the target processor '${PP_DOTNET_TARGET_PROCESSOR}'.")
endif()
file(GLOB PP_NETHOST_HEADERS
	"${PP_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.*-${PP_DOTNET_ARCH}/*/runtimes/*-${PP_DOTNET_ARCH}/native/nethost.h")
if (NOT PP_NETHOST_HEADERS)
	message(FATAL_ERROR
		"The .NET SDK in ${PP_DOTNET_ROOT} has no ${PP_DOTNET_ARCH} app host pack (nethost). ${PP_DOTNET_INSTALL_HINT}")
endif()
list(SORT PP_NETHOST_HEADERS COMPARE NATURAL ORDER DESCENDING)
list(GET PP_NETHOST_HEADERS 0 PP_NETHOST_HEADER)
get_filename_component(PP_NETHOST_DIR "${PP_NETHOST_HEADER}" DIRECTORY)

# Windows links nethost.dll through its import library: the static libnethost.lib is built against the static
# release CRT (/MT) and cannot be linked into the engine, which uses the DLL CRT (/MD, /MDd in Debug). Executables
# that link scripting copy the DLL next to themselves with PP_CopyRuntimeDlls. Elsewhere the static library is used.
if (WIN32)
	set(PP_NETHOST_LIBRARY "${PP_NETHOST_DIR}/nethost.lib")
	set(PP_NETHOST_DLL "${PP_NETHOST_DIR}/nethost.dll")
	if (NOT EXISTS "${PP_NETHOST_LIBRARY}" OR NOT EXISTS "${PP_NETHOST_DLL}")
		message(FATAL_ERROR "The nethost library ${PP_NETHOST_LIBRARY} or ${PP_NETHOST_DLL} is missing. "
			"${PP_DOTNET_INSTALL_HINT}")
	endif()
	add_library(PolygonPounderNetHost SHARED IMPORTED GLOBAL)
	set_target_properties(PolygonPounderNetHost PROPERTIES
		IMPORTED_IMPLIB "${PP_NETHOST_LIBRARY}"
		IMPORTED_LOCATION "${PP_NETHOST_DLL}")
else()
	set(PP_NETHOST_LIBRARY "${PP_NETHOST_DIR}/libnethost.a")
	if (NOT EXISTS "${PP_NETHOST_LIBRARY}")
		message(FATAL_ERROR "The static nethost library ${PP_NETHOST_LIBRARY} is missing. ${PP_DOTNET_INSTALL_HINT}")
	endif()
	add_library(PolygonPounderNetHost STATIC IMPORTED GLOBAL)
	set_target_properties(PolygonPounderNetHost PROPERTIES IMPORTED_LOCATION "${PP_NETHOST_LIBRARY}")
endif()
set_target_properties(PolygonPounderNetHost PROPERTIES
	INTERFACE_INCLUDE_DIRECTORIES "${PP_NETHOST_DIR}"
	INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${PP_NETHOST_DIR}")
add_library(PolygonPounder::NetHost ALIAS PolygonPounderNetHost)

message(STATUS "C# scripting: .NET SDK ${PP_DOTNET_SDK_VERSION} in ${PP_DOTNET_ROOT}, nethost ${PP_NETHOST_LIBRARY}")

# Managed build output, per configuration: <build>/Managed/<Config>.
set(PP_MANAGED_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Managed/$<CONFIG>")

# PP_CopyEngineAssembly(<target>)
#
# Copies the engine's managed assembly (PolygonPounder.Scripting with its runtime configuration) into a Managed folder
# next to the target's executable after every build. A program that ships scripting finds it there at run time:
# GetExecutablePath().parent_path() / "Managed" (Platform/ExecutablePath.h), rather than in the build tree.
function(PP_CopyEngineAssembly Target)
	add_dependencies(${Target} PolygonPounderManaged)
	set(Files "")
	foreach (Extension .dll .pdb .deps.json .runtimeconfig.json)
		list(APPEND Files "${PP_MANAGED_OUTPUT_DIR}/PolygonPounder.Scripting${Extension}")
	endforeach()
	add_custom_command(TARGET ${Target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${Target}>/Managed"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${Files} "$<TARGET_FILE_DIR:${Target}>/Managed"
		VERBATIM)
endfunction()

# PP_AddScriptBindings(<target> GENERATOR <executable target> NAMESPACE <C# namespace> OUTPUT <file.cs>)
#
# Writes C# classes for a game's own components and enums into OUTPUT whenever the generator changes, so the game's
# script project can compile them (pass the file's folder to the project and include it, as Tests/Scripts does).
# GENERATOR is the game's binding generator: an executable linking PolygonPounder::Scripting whose main registers the
# engine's types and the game's, then returns RunScriptBindingTool(Types, argc, argv). The target <target> runs it;
# make the C# project depend on OUTPUT.
function(PP_AddScriptBindings Target)
	cmake_parse_arguments(PARSE_ARGV 1 Arg "" "GENERATOR;NAMESPACE;OUTPUT" "")
	if (NOT Arg_GENERATOR OR NOT Arg_NAMESPACE OR NOT Arg_OUTPUT)
		message(FATAL_ERROR "PP_AddScriptBindings needs GENERATOR, NAMESPACE and OUTPUT")
	endif()
	add_custom_command(
		OUTPUT "${Arg_OUTPUT}"
		COMMAND ${Arg_GENERATOR} "${Arg_OUTPUT}" --namespace "${Arg_NAMESPACE}"
		DEPENDS ${Arg_GENERATOR}
		COMMENT "Generating C# bindings for ${Arg_NAMESPACE}"
		VERBATIM)
	add_custom_target(${Target} DEPENDS "${Arg_OUTPUT}")
endfunction()

# PP_AddDotNetProject(<target> PROJECT <csproj> OUTPUT_DIR <dir> SOURCES <files...> [DEPENDS <deps...>]
#                     [PROPERTIES <Name=Value>...])
#
# Builds a C# project with `dotnet build` into OUTPUT_DIR whenever one of its SOURCES or DEPENDS changes. Debug
# CMake configurations build the Debug configuration of the project, everything else Release. Intermediate files go
# under <build>/Managed/Artifacts, never into the source tree.
function(PP_AddDotNetProject Target)
	cmake_parse_arguments(PARSE_ARGV 1 Arg "" "PROJECT;OUTPUT_DIR" "SOURCES;DEPENDS;PROPERTIES")
	get_filename_component(ProjectName "${Arg_PROJECT}" NAME_WLE)
	set(Stamp "${CMAKE_BINARY_DIR}/Managed/Stamps/${Target}-$<CONFIG>.stamp")
	set(Properties "")
	foreach (Property IN LISTS Arg_PROPERTIES)
		list(APPEND Properties "-p:${Property}")
	endforeach()
	add_custom_command(
		OUTPUT "${Stamp}"
		BYPRODUCTS "${Arg_OUTPUT_DIR}/${ProjectName}.dll"
		COMMAND "${CMAKE_COMMAND}" -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
			DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
			"${PP_DOTNET_EXECUTABLE}" build "${Arg_PROJECT}"
			--configuration $<IF:$<CONFIG:Debug>,Debug,Release>
			--output "${Arg_OUTPUT_DIR}"
			--artifacts-path "${CMAKE_BINARY_DIR}/Managed/Artifacts"
			--nologo --verbosity quiet "-clp:NoSummary"
			${Properties}
		COMMAND "${CMAKE_COMMAND}" -E touch "${Stamp}"
		DEPENDS "${Arg_PROJECT}" ${Arg_SOURCES} ${Arg_DEPENDS}
		COMMENT "Building C# project ${ProjectName}"
		VERBATIM)
	add_custom_target(${Target} ALL DEPENDS "${Stamp}")
endfunction()
