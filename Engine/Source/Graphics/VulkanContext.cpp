#include "Graphics/VulkanContext.h"

#include "Core/Log.h"
#include "Graphics/VulkanUtils.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstring>

namespace
{
constexpr const char* ValidationLayerName = "VK_LAYER_KHRONOS_validation";

bool HasExtension(const std::vector<VkExtensionProperties>& Available, const char* Name)
{
	return std::any_of(Available.begin(),
					   Available.end(),
					   [Name](const VkExtensionProperties& Extension)
					   { return std::strcmp(Extension.extensionName, Name) == 0; });
}

void AddUnique(std::vector<std::string>& Names, const char* Name)
{
	if (std::find(Names.begin(), Names.end(), Name) == Names.end())
	{
		Names.emplace_back(Name);
	}
}

int32 ScoreDeviceType(VkPhysicalDeviceType Type, bool bPreferDiscrete)
{
	switch (Type)
	{
		case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
			return bPreferDiscrete ? 1000 : 500;
		case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
			return bPreferDiscrete ? 500 : 1000;
		case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
			return 100;
		case VK_PHYSICAL_DEVICE_TYPE_CPU:
			return 10;
		default:
			return 1;
	}
}

struct FQueueChoice
{
	bool bFound = false;
	uint32 Family = 0;
};

/** Finds a queue family that can do graphics and compute (and present, if a surface is given). */
FQueueChoice FindQueueFamily(VkPhysicalDevice Device, VkSurfaceKHR Surface)
{
	uint32 Count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(Device, &Count, nullptr);
	std::vector<VkQueueFamilyProperties> Families(Count);
	vkGetPhysicalDeviceQueueFamilyProperties(Device, &Count, Families.data());

	for (uint32 Index = 0; Index < Count; ++Index)
	{
		constexpr VkQueueFlags Required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
		if ((Families[Index].queueFlags & Required) != Required)
		{
			continue;
		}
		if (Surface != VK_NULL_HANDLE)
		{
			VkBool32 bPresent = VK_FALSE;
			vkGetPhysicalDeviceSurfaceSupportKHR(Device, Index, Surface, &bPresent);
			if (bPresent != VK_TRUE)
			{
				continue;
			}
		}
		return FQueueChoice{true, Index};
	}
	return FQueueChoice{};
}

std::vector<VkExtensionProperties> GetDeviceExtensions(VkPhysicalDevice Device)
{
	uint32 Count = 0;
	vkEnumerateDeviceExtensionProperties(Device, nullptr, &Count, nullptr);
	std::vector<VkExtensionProperties> Extensions(Count);
	vkEnumerateDeviceExtensionProperties(Device, nullptr, &Count, Extensions.data());
	return Extensions;
}

/** The engine (through NVRHI) needs timeline semaphores, synchronization2 and dynamic rendering. */
bool SupportsRequiredFeatures(VkPhysicalDevice Device)
{
	VkPhysicalDeviceVulkan13Features Features13 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
	VkPhysicalDeviceVulkan12Features Features12 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
	Features12.pNext = &Features13;
	VkPhysicalDeviceFeatures2 Features2 =
		MakeVulkanStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
	Features2.pNext = &Features12;
	vkGetPhysicalDeviceFeatures2(Device, &Features2);
	return Features12.timelineSemaphore == VK_TRUE && Features13.synchronization2 == VK_TRUE &&
		   Features13.dynamicRendering == VK_TRUE;
}
} // namespace

VKAPI_ATTR VkBool32 VKAPI_CALL FVulkanContext::OnDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT Severity,
															  VkDebugUtilsMessageTypeFlagsEXT Types,
															  const VkDebugUtilsMessengerCallbackDataEXT* Data,
															  void* UserData)
{
	FVulkanContext* Context = static_cast<FVulkanContext*>(UserData);
	if ((Severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
	{
		if (IsVulkanValidationError(Severity, Types))
		{
			Context->ValidationErrorCount.fetch_add(1);
		}
		PP_LOG(Vulkan, Error, "%s", Data->pMessage);
	}
	else if ((Severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0)
	{
		PP_LOG(Vulkan, Warning, "%s", Data->pMessage);
	}
	else
	{
		PP_LOG(Vulkan, Verbose, "%s", Data->pMessage);
	}
	return VK_FALSE;
}

std::unique_ptr<FVulkanContext> FVulkanContext::Create(const FVulkanContextDesc& Desc, GLFWwindow* Window)
{
	std::unique_ptr<FVulkanContext> Context(new FVulkanContext());
	if (!Context->CreateInstance(Desc, Window))
	{
		return nullptr;
	}
	if (Window != nullptr)
	{
		const VkResult Result = glfwCreateWindowSurface(Context->Instance, Window, nullptr, &Context->Surface);
		if (Result != VK_SUCCESS)
		{
			PP_LOG(Vulkan, Error, "Failed to create window surface (VkResult %d)", static_cast<int>(Result));
			return nullptr;
		}
	}
	if (!Context->SelectPhysicalDevice(Desc) || !Context->CreateLogicalDevice())
	{
		return nullptr;
	}
	PP_LOG(Vulkan,
		   Log,
		   "Using adapter '%s'%s",
		   Context->AdapterName.c_str(),
		   Context->bValidationEnabled ? " (validation enabled)" : "");
	return Context;
}

FVulkanContext::~FVulkanContext()
{
	if (Device != VK_NULL_HANDLE)
	{
		vkDeviceWaitIdle(Device);
		vkDestroyDevice(Device, nullptr);
	}
	if (Surface != VK_NULL_HANDLE)
	{
		vkDestroySurfaceKHR(Instance, Surface, nullptr);
	}
	if (DebugMessenger != VK_NULL_HANDLE)
	{
		const auto Destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(Instance, "vkDestroyDebugUtilsMessengerEXT"));
		if (Destroy != nullptr)
		{
			Destroy(Instance, DebugMessenger, nullptr);
		}
	}
	if (Instance != VK_NULL_HANDLE)
	{
		vkDestroyInstance(Instance, nullptr);
	}
}

bool FVulkanContext::CreateInstance(const FVulkanContextDesc& Desc, GLFWwindow* Window)
{
	uint32 LoaderVersion = VK_API_VERSION_1_0;
	vkEnumerateInstanceVersion(&LoaderVersion);
	if (LoaderVersion < VK_API_VERSION_1_1)
	{
		PP_LOG(Vulkan, Error, "Vulkan loader is too old (needs 1.1+)");
		return false;
	}

	uint32 ExtensionCount = 0;
	vkEnumerateInstanceExtensionProperties(nullptr, &ExtensionCount, nullptr);
	std::vector<VkExtensionProperties> Available(ExtensionCount);
	vkEnumerateInstanceExtensionProperties(nullptr, &ExtensionCount, Available.data());

	std::vector<std::string> Names;
	if (Window != nullptr)
	{
		if (glfwVulkanSupported() != GLFW_TRUE)
		{
			PP_LOG(Vulkan, Error, "GLFW reports no Vulkan presentation support on this system");
			return false;
		}
		uint32 GlfwCount = 0;
		const char** GlfwNames = glfwGetRequiredInstanceExtensions(&GlfwCount);
		for (uint32 Index = 0; GlfwNames != nullptr && Index < GlfwCount; ++Index)
		{
			AddUnique(Names, GlfwNames[Index]);
		}
	}

	VkInstanceCreateFlags Flags = 0;
	if (HasExtension(Available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
	{
		AddUnique(Names, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
		Flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
		bPortabilityEnumeration = true;
	}

	std::vector<const char*> Layers;
	if (Desc.bEnableValidation)
	{
		uint32 LayerCount = 0;
		vkEnumerateInstanceLayerProperties(&LayerCount, nullptr);
		std::vector<VkLayerProperties> AvailableLayers(LayerCount);
		vkEnumerateInstanceLayerProperties(&LayerCount, AvailableLayers.data());
		const bool bHasLayer = std::any_of(AvailableLayers.begin(),
										   AvailableLayers.end(),
										   [](const VkLayerProperties& Layer)
										   { return std::strcmp(Layer.layerName, ValidationLayerName) == 0; });
		if (bHasLayer && HasExtension(Available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
		{
			Layers.push_back(ValidationLayerName);
			AddUnique(Names, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
			bValidationEnabled = true;
		}
		else
		{
			PP_LOG(Vulkan, Warning, "Validation requested but %s is not installed", ValidationLayerName);
		}
	}

	for (const std::string& Name : Names)
	{
		if (!HasExtension(Available, Name.c_str()))
		{
			PP_LOG(Vulkan, Error, "Required instance extension %s is missing", Name.c_str());
			return false;
		}
	}
	ExtensionNameStorage.assign(Names.begin(), Names.end());
	for (const std::string& Name : ExtensionNameStorage)
	{
		InstanceExtensions.push_back(Name.c_str());
	}

	VkApplicationInfo AppInfo = MakeVulkanStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
	AppInfo.pApplicationName = "Polygon Pounder";
	AppInfo.pEngineName = "Polygon Pounder";
	AppInfo.apiVersion = std::min(LoaderVersion, static_cast<uint32>(VK_API_VERSION_1_3));

	VkDebugUtilsMessengerCreateInfoEXT MessengerInfo =
		MakeVulkanStruct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
	MessengerInfo.messageSeverity =
		VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
	MessengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
								VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
								VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
	MessengerInfo.pfnUserCallback = &FVulkanContext::OnDebugMessage;
	MessengerInfo.pUserData = this;

	VkInstanceCreateInfo CreateInfo = MakeVulkanStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
	CreateInfo.flags = Flags;
	CreateInfo.pApplicationInfo = &AppInfo;
	CreateInfo.enabledLayerCount = static_cast<uint32>(Layers.size());
	CreateInfo.ppEnabledLayerNames = Layers.data();
	CreateInfo.enabledExtensionCount = static_cast<uint32>(InstanceExtensions.size());
	CreateInfo.ppEnabledExtensionNames = InstanceExtensions.data();
	// Chaining the messenger also covers vkCreateInstance / vkDestroyInstance themselves.
	if (bValidationEnabled)
	{
		CreateInfo.pNext = &MessengerInfo;
	}

	const VkResult Result = vkCreateInstance(&CreateInfo, nullptr, &Instance);
	if (Result != VK_SUCCESS)
	{
		PP_LOG(Vulkan, Error, "vkCreateInstance failed (VkResult %d)", static_cast<int>(Result));
		return false;
	}

	if (bValidationEnabled)
	{
		const auto Create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(Instance, "vkCreateDebugUtilsMessengerEXT"));
		if (Create == nullptr || Create(Instance, &MessengerInfo, nullptr, &DebugMessenger) != VK_SUCCESS)
		{
			PP_LOG(Vulkan, Warning, "Could not create the debug messenger; validation output is disabled");
			bValidationEnabled = false;
		}
	}
	return true;
}

bool FVulkanContext::SelectPhysicalDevice(const FVulkanContextDesc& Desc)
{
	uint32 Count = 0;
	vkEnumeratePhysicalDevices(Instance, &Count, nullptr);
	std::vector<VkPhysicalDevice> Devices(Count);
	vkEnumeratePhysicalDevices(Instance, &Count, Devices.data());

	int32 BestScore = -1;
	for (VkPhysicalDevice Candidate : Devices)
	{
		VkPhysicalDeviceProperties Properties;
		vkGetPhysicalDeviceProperties(Candidate, &Properties);

		if (Properties.apiVersion < VK_API_VERSION_1_3 || !SupportsRequiredFeatures(Candidate))
		{
			PP_LOG(Vulkan,
				   Verbose,
				   "Skipping '%s': needs Vulkan 1.3 (timeline semaphores, synchronization2, dynamic rendering)",
				   Properties.deviceName);
			continue;
		}
		if (!FindQueueFamily(Candidate, Surface).bFound)
		{
			PP_LOG(Vulkan,
				   Verbose,
				   "Skipping '%s': no graphics+compute%s queue",
				   Properties.deviceName,
				   Surface != VK_NULL_HANDLE ? "+present" : "");
			continue;
		}
		if (Surface != VK_NULL_HANDLE && !HasExtension(GetDeviceExtensions(Candidate), VK_KHR_SWAPCHAIN_EXTENSION_NAME))
		{
			continue;
		}

		int32 Score = ScoreDeviceType(Properties.deviceType, Desc.bPreferDiscreteGpu);
		if (!Desc.PreferredAdapterName.empty() &&
			std::strstr(Properties.deviceName, Desc.PreferredAdapterName.c_str()) != nullptr)
		{
			Score += 100000;
		}
		if (Score > BestScore)
		{
			BestScore = Score;
			PhysicalDevice = Candidate;
			AdapterName = Properties.deviceName;
		}
	}

	if (PhysicalDevice == VK_NULL_HANDLE)
	{
		PP_LOG(Vulkan,
			   Error,
			   "No Vulkan device supports the engine's requirements (Vulkan 1.3 with timeline semaphores, "
			   "synchronization2 and dynamic rendering)");
		return false;
	}
	QueueFamilyIndex = FindQueueFamily(PhysicalDevice, Surface).Family;
	return true;
}

bool FVulkanContext::CreateLogicalDevice()
{
	const std::vector<VkExtensionProperties> Available = GetDeviceExtensions(PhysicalDevice);
	std::vector<std::string> Names;
	if (Surface != VK_NULL_HANDLE)
	{
		AddUnique(Names, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	}
	// Mandatory to enable whenever a device advertises it (MoltenVK and other portability layers).
	if (HasExtension(Available, "VK_KHR_portability_subset"))
	{
		AddUnique(Names, "VK_KHR_portability_subset");
	}
	for (const std::string& Name : Names)
	{
		ExtensionNameStorage.push_back(Name);
		DeviceExtensions.push_back(ExtensionNameStorage.back().c_str());
	}

	// Query what the device supports, then enable the subset the engine and NVRHI use.
	VkPhysicalDeviceVulkan11Features Supported11 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
	VkPhysicalDeviceVulkan12Features Supported12 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
	Supported11.pNext = &Supported12;
	VkPhysicalDeviceFeatures2 SupportedFeatures =
		MakeVulkanStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
	SupportedFeatures.pNext = &Supported11;
	vkGetPhysicalDeviceFeatures2(PhysicalDevice, &SupportedFeatures);

	VkPhysicalDeviceVulkan11Features Enabled11 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
	Enabled11.shaderDrawParameters = Supported11.shaderDrawParameters;

	VkPhysicalDeviceVulkan12Features Enabled12 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
	Enabled12.timelineSemaphore = VK_TRUE;
	Enabled12.bufferDeviceAddress = Supported12.bufferDeviceAddress;
	Enabled12.descriptorIndexing = Supported12.descriptorIndexing;
	Enabled12.runtimeDescriptorArray = Supported12.runtimeDescriptorArray;
	Enabled12.descriptorBindingPartiallyBound = Supported12.descriptorBindingPartiallyBound;
	Enabled12.descriptorBindingVariableDescriptorCount = Supported12.descriptorBindingVariableDescriptorCount;
	Enabled12.shaderSampledImageArrayNonUniformIndexing = Supported12.shaderSampledImageArrayNonUniformIndexing;
	Enabled12.descriptorBindingSampledImageUpdateAfterBind = Supported12.descriptorBindingSampledImageUpdateAfterBind;
	Enabled12.descriptorBindingStorageImageUpdateAfterBind = Supported12.descriptorBindingStorageImageUpdateAfterBind;
	Enabled12.descriptorBindingStorageBufferUpdateAfterBind = Supported12.descriptorBindingStorageBufferUpdateAfterBind;
	Enabled12.descriptorBindingUniformBufferUpdateAfterBind = Supported12.descriptorBindingUniformBufferUpdateAfterBind;
	bBufferDeviceAddressEnabled = Enabled12.bufferDeviceAddress == VK_TRUE;
	VkPhysicalDeviceVulkan13Features Enabled13 =
		MakeVulkanStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
	Enabled13.synchronization2 = VK_TRUE;
	Enabled13.dynamicRendering = VK_TRUE;
	Enabled12.pNext = &Enabled13;
	Enabled11.pNext = &Enabled12;

	const VkPhysicalDeviceFeatures& Base = SupportedFeatures.features;
	VkPhysicalDeviceFeatures2 EnabledFeatures =
		MakeVulkanStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
	EnabledFeatures.features.samplerAnisotropy = Base.samplerAnisotropy;
	if (Base.samplerAnisotropy == VK_TRUE)
	{
		VkPhysicalDeviceProperties Properties;
		vkGetPhysicalDeviceProperties(PhysicalDevice, &Properties);
		MaxAnisotropy = Properties.limits.maxSamplerAnisotropy;
	}
	EnabledFeatures.features.fillModeNonSolid = Base.fillModeNonSolid;
	EnabledFeatures.features.depthClamp = Base.depthClamp;
	EnabledFeatures.features.independentBlend = Base.independentBlend;
	EnabledFeatures.features.textureCompressionBC = Base.textureCompressionBC;
	EnabledFeatures.features.shaderImageGatherExtended = Base.shaderImageGatherExtended;
	EnabledFeatures.features.multiDrawIndirect = Base.multiDrawIndirect;
	EnabledFeatures.pNext = &Enabled11;

	const float Priority = 1.0f;
	VkDeviceQueueCreateInfo QueueInfo =
		MakeVulkanStruct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
	QueueInfo.queueFamilyIndex = QueueFamilyIndex;
	QueueInfo.queueCount = 1;
	QueueInfo.pQueuePriorities = &Priority;

	VkDeviceCreateInfo CreateInfo = MakeVulkanStruct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
	CreateInfo.pNext = &EnabledFeatures;
	CreateInfo.queueCreateInfoCount = 1;
	CreateInfo.pQueueCreateInfos = &QueueInfo;
	CreateInfo.enabledExtensionCount = static_cast<uint32>(DeviceExtensions.size());
	CreateInfo.ppEnabledExtensionNames = DeviceExtensions.data();

	const VkResult Result = vkCreateDevice(PhysicalDevice, &CreateInfo, nullptr, &Device);
	if (Result != VK_SUCCESS)
	{
		PP_LOG(Vulkan, Error, "vkCreateDevice failed (VkResult %d)", static_cast<int>(Result));
		return false;
	}
	vkGetDeviceQueue(Device, QueueFamilyIndex, 0, &Queue);
	return true;
}
