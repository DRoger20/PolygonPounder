#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/VulkanContext.h"

#include <nvrhi/nvrhi.h>

#include <vector>

struct GLFWwindow;

/**
 * Presentation swapchain wrapped in NVRHI textures. Internal to the graphics module; use FRenderDevice.
 * Rebuilds itself when the window is resized or the surface becomes out of date.
 */
class FSwapchain
{
public:
	/**
	 * RawDevice must be the nvrhi::vulkan device (not the validation wrapper) because semaphore interop is a
	 * Vulkan-specific API. Device is what resources are created through.
	 */
	FSwapchain(FVulkanContext& InContext,
			   nvrhi::IDevice* InRawDevice,
			   nvrhi::IDevice* InDevice,
			   GLFWwindow* InWindow,
			   bool bInVsync);
	~FSwapchain();

	FSwapchain(const FSwapchain&) = delete;
	FSwapchain& operator=(const FSwapchain&) = delete;

	/** Builds the swapchain for the current window size. False if the surface has no usable size (minimised). */
	bool Create();

	/** Acquires the next image. False if rendering is not possible this frame. */
	bool Acquire();

	/** Submits the pending signal and presents the acquired image. */
	bool Present();

	nvrhi::ITexture* GetBackBuffer() const;
	nvrhi::IFramebuffer* GetBackBufferFramebuffer() const;

	nvrhi::Format GetFormat() const { return Format; }

private:
	static constexpr uint32 FramesInFlight = 2;

	bool Rebuild();
	void Destroy(bool bKeepSwapchainHandle);
	bool IsWindowSizeStale() const;

	FVulkanContext& Context;
	nvrhi::IDevice* RawDevice;
	nvrhi::IDevice* Device;
	GLFWwindow* Window;
	bool bVsync;

	VkSwapchainKHR Handle = VK_NULL_HANDLE;
	VkExtent2D Extent{0, 0};
	nvrhi::Format Format = nvrhi::Format::UNKNOWN;
	std::vector<nvrhi::TextureHandle> Textures;
	std::vector<nvrhi::FramebufferHandle> Framebuffers;
	std::vector<VkSemaphore> AcquireSemaphores;
	std::vector<VkSemaphore> PresentSemaphores;
	nvrhi::EventQueryHandle FrameQueries[FramesInFlight];
	bool bFrameQueryPending[FramesInFlight] = {false, false};
	uint32 FrameCounter = 0;
	uint32 AcquireCounter = 0;
	uint32 ImageIndex = 0;
	bool bNeedsRebuild = false;
	bool bImageAcquired = false;
};
