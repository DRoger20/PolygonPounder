#pragma once

#include "Core/CoreTypes.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

struct FVulkanContextDesc
{
	/** Enables VK_LAYER_KHRONOS_validation when it is installed. Messages are routed to FLog. */
	bool bEnableValidation = false;

	/** Prefer a discrete GPU over an integrated one when several adapters qualify. */
	bool bPreferDiscreteGpu = true;

	/** If non-empty, an adapter whose name contains this text (case sensitive) is chosen when it qualifies. */
	std::string PreferredAdapterName;
};

/**
 * Owns the VkInstance, optional VkSurfaceKHR, VkPhysicalDevice and VkDevice with a single graphics+compute
 * queue. This is the thin layer that sits below NVRHI. Pass a window to create a presentable context;
 * pass nullptr for headless (offscreen) rendering.
 */
class FVulkanContext
{
public:
	/** Returns nullptr (after logging the reason) if no suitable Vulkan device exists. */
	static std::unique_ptr<FVulkanContext> Create(const FVulkanContextDesc& Desc, GLFWwindow* Window = nullptr);

	~FVulkanContext();

	FVulkanContext(const FVulkanContext&) = delete;
	FVulkanContext& operator=(const FVulkanContext&) = delete;

	VkInstance GetInstance() const { return Instance; }

	VkSurfaceKHR GetSurface() const { return Surface; }

	VkPhysicalDevice GetPhysicalDevice() const { return PhysicalDevice; }

	VkDevice GetDevice() const { return Device; }

	VkQueue GetQueue() const { return Queue; }

	uint32 GetQueueFamilyIndex() const { return QueueFamilyIndex; }

	const std::string& GetAdapterName() const { return AdapterName; }

	bool IsValidationEnabled() const { return bValidationEnabled; }

	bool IsBufferDeviceAddressEnabled() const { return bBufferDeviceAddressEnabled; }

	/** How many samples a texture filter may take along a slanted surface; 1 if it cannot. */
	float GetMaxAnisotropy() const { return MaxAnisotropy; }

	/** Number of validation errors reported since creation. Tests assert this stays zero. */
	uint32 GetValidationErrorCount() const { return ValidationErrorCount.load(); }

	const std::vector<const char*>& GetEnabledInstanceExtensions() const { return InstanceExtensions; }

	const std::vector<const char*>& GetEnabledDeviceExtensions() const { return DeviceExtensions; }

private:
	FVulkanContext() = default;

	bool CreateInstance(const FVulkanContextDesc& Desc, GLFWwindow* Window);
	bool SelectPhysicalDevice(const FVulkanContextDesc& Desc);
	bool CreateLogicalDevice();

	static VKAPI_ATTR VkBool32 VKAPI_CALL OnDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT Severity,
														 VkDebugUtilsMessageTypeFlagsEXT Types,
														 const VkDebugUtilsMessengerCallbackDataEXT* Data,
														 void* UserData);

	VkInstance Instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT DebugMessenger = VK_NULL_HANDLE;
	VkSurfaceKHR Surface = VK_NULL_HANDLE;
	VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;
	VkDevice Device = VK_NULL_HANDLE;
	VkQueue Queue = VK_NULL_HANDLE;
	uint32 QueueFamilyIndex = 0;
	std::string AdapterName;
	bool bValidationEnabled = false;
	bool bPortabilityEnumeration = false;
	bool bBufferDeviceAddressEnabled = false;
	float MaxAnisotropy = 1.0f;
	std::atomic<uint32> ValidationErrorCount{0};
	std::vector<const char*> InstanceExtensions;
	std::vector<const char*> DeviceExtensions;
	// Owns the storage the extension name pointers above refer to.
	// A deque never relocates existing elements on push_back, so the c_str() pointers stay valid.
	std::deque<std::string> ExtensionNameStorage;
};
