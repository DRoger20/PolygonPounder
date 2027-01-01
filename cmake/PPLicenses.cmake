# The licences of the software that a game contains: nearly all of them ask that their text goes along with a program.
#
#   PP_AddLicenses(<target>)
#
# Writes ThirdPartyLicenses.txt, with the licences of everything that this build of the engine puts into a game, and
# copies it next to the target's executable. Exports copy the player's folder, and this file with it. The texts are
# those that the fetched sources come with. One that is missing stops the configuration, so that a new version of a
# library cannot lose its licence unnoticed. Whoever adds a library to the engine's runtime adds it here; what only the
# editor or the tests have is in no game. .NET has its licences next to it when a game brings it (ExportGame).

set(PP_LICENSES_FILE "${PROJECT_BINARY_DIR}/ThirdPartyLicenses.txt")

function(PP_WriteLicenses)
	set(Text "This game is made with the Polygon Pounder engine, which contains the software below.\n")
	macro(PP_AppendLicense Name About File)
		if (NOT EXISTS "${File}")
			message(FATAL_ERROR "The licence of ${Name} is not where it was: ${File} (cmake/PPLicenses.cmake)")
		endif()
		file(READ "${File}" License)
		string(REPLACE "\r\n" "\n" License "${License}")
		string(STRIP "${License}" License)
		string(REPEAT "=" 80 Line)
		string(APPEND Text "\n\n${Line}\n${Name}: ${About}\n${Line}\n\n${License}\n")
	endmacro()

	PP_AppendLicense("GLFW" "windows and input" "${glfw_SOURCE_DIR}/LICENSE.md")
	PP_AppendLicense("GLM" "mathematics" "${glm_SOURCE_DIR}/copying.txt")
	# It says in its headers whose code it contains.
	string(CONCAT AboutJson "scene and project files. Parts of it are copyright (c) 2008-2009 Björn Hoehrmann and "
		"copyright (c) 2009 Florian Loitsch, under the same licence, and copyright (c) 2018 The Abseil Authors, under the "
		"Apache License 2.0, which is below with Roboto")
	PP_AppendLicense("JSON for Modern C++" "${AboutJson}" "${nlohmann_json_SOURCE_DIR}/LICENSE.MIT")
	PP_AppendLicense("stb" "images and fonts" "${stb_SOURCE_DIR}/LICENSE")
	PP_AppendLicense("ufbx" "model files" "${ufbx_SOURCE_DIR}/LICENSE")
	PP_AppendLicense("meshoptimizer" "simpler meshes for the distance" "${meshoptimizer_SOURCE_DIR}/LICENSE.md")
	PP_AppendLicense("Roboto" "the default font" "${PROJECT_SOURCE_DIR}/Engine/Content/Fonts/LICENSE.txt")
	if (PP_WITH_GRAPHICS)
		PP_AppendLicense("NVRHI" "graphics" "${nvrhi_SOURCE_DIR}/LICENSE.txt")
		PP_AppendLicense("Vulkan-Headers" "graphics" "${nvrhi_SOURCE_DIR}/ThirdPartyLicenses.txt")
	endif()
	if (PP_WITH_GRAPHICS AND APPLE)
		# PPMacVulkan.cmake: what Homebrew has does not come with all of their texts, nor with those of their parts.
		set(Folder "${PROJECT_SOURCE_DIR}/Engine/ThirdParty/Licenses")
		PP_AppendLicense("MoltenVK and the Vulkan loader" "graphics, with SPIRV-Cross and SPIRV-Tools"
			"${Folder}/Apache-2.0.txt")
		PP_AppendLicense("SPIRV-Headers" "a part of MoltenVK" "${Folder}/SPIRV-Headers.txt")
		PP_AppendLicense("cereal" "a part of MoltenVK" "${Folder}/cereal.txt")
		PP_AppendLicense("cJSON" "a part of the Vulkan loader" "${Folder}/cJSON.txt")
	endif()
	if (PP_WITH_PHYSICS)
		PP_AppendLicense("Jolt Physics" "physics" "${joltphysics_SOURCE_DIR}/LICENSE")
	endif()
	if (PP_WITH_NAVIGATION)
		PP_AppendLicense("Recast Navigation" "finding ways" "${recastnavigation_SOURCE_DIR}/License.txt")
	endif()
	if (PP_WITH_AUDIO)
		PP_AppendLicense("miniaudio" "sound" "${miniaudio_SOURCE_DIR}/LICENSE")
	endif()
	# Left as it is when nothing changed, so that programs are not linked again for it.
	file(CONFIGURE OUTPUT "${PP_LICENSES_FILE}" CONTENT "@Text@" @ONLY NEWLINE_STYLE LF)
endfunction()

function(PP_AddLicenses Target)
	add_custom_command(TARGET ${Target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PP_LICENSES_FILE}" "$<TARGET_FILE_DIR:${Target}>"
		VERBATIM)
	set_property(TARGET ${Target} APPEND PROPERTY LINK_DEPENDS "${PP_LICENSES_FILE}")
endfunction()

PP_WriteLicenses()
