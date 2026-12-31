# Vulkan for macOS, which has none of its own: the loader, and MoltenVK, the driver that runs it on Metal. Players do not
# have them, so games bring both. Include this after find_package(Vulkan).
#
# It makes a copy of the loader in <build>/Vulkan that programs find by their rpath, not where Homebrew has it, and has
# everything linked with that (Vulkan_LIBRARY). Programs of the build tree find it there. GLFW asks for the loader by its
# name alone, for which macOS looks at the program's rpath too.
#
#   PP_CopyVulkan(<target>)
#
# puts the loader and the driver next to a program, which finds the loader by its rpath, and the driver by
# UseOwnVulkanDriver (Platform/VulkanDriver.h).

set(PP_MAC_VULKAN_DIR "${PROJECT_BINARY_DIR}/Vulkan")
file(REAL_PATH "${Vulkan_LIBRARY}" PP_MAC_VULKAN_LOADER)
get_filename_component(PP_MAC_VULKAN_LOADER_DIR "${Vulkan_LIBRARY}" DIRECTORY)
find_file(PP_MOLTENVK_LIBRARY libMoltenVK.dylib
	HINTS "${PP_MAC_VULKAN_LOADER_DIR}" /opt/homebrew/lib /usr/local/lib
	DOC "MoltenVK, which games for macOS bring with them")
if (NOT PP_MAC_VULKAN_LOADER MATCHES "\\.dylib$")
	message(FATAL_ERROR "The Vulkan loader ${PP_MAC_VULKAN_LOADER} is no .dylib that games could bring with them: "
		"install it with 'brew install vulkan-loader'")
endif()
if (NOT PP_MOLTENVK_LIBRARY)
	message(FATAL_ERROR "MoltenVK (libMoltenVK.dylib) was not found: install it with 'brew install molten-vk'")
endif()
file(REAL_PATH "${PP_MOLTENVK_LIBRARY}" PP_MOLTENVK_FILE)

# Only copied when it changed, or everything would be linked again after each configuration.
set(PP_MAC_VULKAN_COPY "${PP_MAC_VULKAN_DIR}/libvulkan.1.dylib")
if (NOT EXISTS "${PP_MAC_VULKAN_COPY}" OR "${PP_MAC_VULKAN_LOADER}" IS_NEWER_THAN "${PP_MAC_VULKAN_COPY}"
	OR "${PP_MOLTENVK_FILE}" IS_NEWER_THAN "${PP_MAC_VULKAN_COPY}")
	file(MAKE_DIRECTORY "${PP_MAC_VULKAN_DIR}/vulkan/icd.d")
	file(COPY_FILE "${PP_MAC_VULKAN_LOADER}" "${PP_MAC_VULKAN_COPY}")
	file(COPY_FILE "${PP_MOLTENVK_FILE}" "${PP_MAC_VULKAN_DIR}/libMoltenVK.dylib")
	# Homebrew's files are read only. A library that was changed has to be signed again, or macOS does not load it.
	file(CHMOD "${PP_MAC_VULKAN_COPY}" "${PP_MAC_VULKAN_DIR}/libMoltenVK.dylib" PERMISSIONS
		OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
	execute_process(
		COMMAND install_name_tool -id "@rpath/libvulkan.1.dylib" "${PP_MAC_VULKAN_COPY}"
		COMMAND_ERROR_IS_FATAL ANY)
	execute_process(COMMAND codesign --force --sign - "${PP_MAC_VULKAN_COPY}" COMMAND_ERROR_IS_FATAL ANY)
endif()
# Tells the loader where the driver is, from the manifest's own folder on. MoltenVK is no complete Vulkan, which programs
# have to say they know.
file(CONFIGURE OUTPUT "${PP_MAC_VULKAN_DIR}/vulkan/icd.d/MoltenVK_icd.json" CONTENT [[
{
	"file_format_version": "1.0.0",
	"ICD": {
		"library_path": "../../libMoltenVK.dylib",
		"api_version": "1.3.0",
		"is_portability_driver": true
	}
}
]] @ONLY NEWLINE_STYLE LF)
set(Vulkan_LIBRARY "${PP_MAC_VULKAN_COPY}")
message(STATUS "Games for macOS bring ${PP_MAC_VULKAN_LOADER} and ${PP_MOLTENVK_FILE}")

function(PP_CopyVulkan Target)
	# Nowhere else: a build folder in it would hide on this machine what is missing on others.
	set_target_properties(${Target} PROPERTIES INSTALL_RPATH "@executable_path" BUILD_WITH_INSTALL_RPATH TRUE)
	add_custom_command(TARGET ${Target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different
			"${PP_MAC_VULKAN_DIR}/libvulkan.1.dylib" "${PP_MAC_VULKAN_DIR}/libMoltenVK.dylib" "$<TARGET_FILE_DIR:${Target}>"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${Target}>/vulkan/icd.d"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different
			"${PP_MAC_VULKAN_DIR}/vulkan/icd.d/MoltenVK_icd.json" "$<TARGET_FILE_DIR:${Target}>/vulkan/icd.d"
		VERBATIM)
endfunction()
