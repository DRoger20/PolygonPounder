#include "Platform/VulkanDriver.h"

#if defined(__APPLE__)
#include <cstdlib>
#include <system_error>

void UseOwnVulkanDriver(const std::filesystem::path& ProgramFolder)
{
	const std::filesystem::path Manifest = ProgramFolder / "vulkan" / "icd.d" / "MoltenVK_icd.json";
	std::error_code Error;
	if (std::getenv("VK_ICD_FILENAMES") == nullptr && std::filesystem::is_regular_file(Manifest, Error))
	{
		// 0: one that is there already stays.
		setenv("VK_DRIVER_FILES", Manifest.c_str(), 0);
	}
}
#else
void UseOwnVulkanDriver(const std::filesystem::path&) {}
#endif
