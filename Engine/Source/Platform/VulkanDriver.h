#pragma once

#include <filesystem>

/**
 * Has Vulkan use the driver that a program brings along: on macOS MoltenVK, whose manifest is
 * vulkan/icd.d/MoltenVK_icd.json in the program's folder (cmake/PPMacVulkan.cmake). Call it before anything uses
 * Vulkan. It does nothing if there is no such file, where the environment already names drivers (VK_DRIVER_FILES or
 * VK_ICD_FILENAMES), and on other systems, whose graphics drivers have Vulkan.
 */
void UseOwnVulkanDriver(const std::filesystem::path& ProgramFolder);
