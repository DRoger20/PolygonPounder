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
