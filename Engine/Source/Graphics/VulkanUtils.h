#pragma once

#include <vulkan/vulkan.h>

/** Value-initialises a Vulkan structure and sets its sType. Avoids partial brace initialisation warnings. */
template <typename TStruct>
TStruct MakeVulkanStruct(VkStructureType Type)
{
	TStruct Result{};
	Result.sType = Type;
	return Result;
}

/**
 * True when a debug messenger message is a validation error, which FVulkanContext counts and tests require to stay
 * zero. Errors of other types are not counted: those come from the loader about the machine's setup, such as an
 * overlay's implicit layer whose manifest no longer exists, which the loader skips and which no engine code causes.
 */
inline bool IsVulkanValidationError(VkDebugUtilsMessageSeverityFlagBitsEXT Severity,
									VkDebugUtilsMessageTypeFlagsEXT Types)
{
	return (Severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0 &&
		   (Types & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) != 0;
}
