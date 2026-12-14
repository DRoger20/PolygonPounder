#include "Graphics/Swapchain.h"

#include "Core/Log.h"
#include "Graphics/VulkanUtils.h"

#include <nvrhi/vulkan.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <limits>

namespace
{
struct FFormatChoice
{
	VkFormat VulkanFormat;
	nvrhi::Format NvrhiFormat;
};

// Linear 8-bit formats: lighting is done in HDR targets and tonemapped into these.
constexpr FFormatChoice SupportedFormats[] = {
	{VK_FORMAT_B8G8R8A8_UNORM, nvrhi::Format::BGRA8_UNORM},
	{VK_FORMAT_R8G8B8A8_UNORM, nvrhi::Format::RGBA8_UNORM},
};
} // namespace

FSwapchain::FSwapchain(FVulkanContext& InContext,
					   nvrhi::IDevice* InRawDevice,
					   nvrhi::IDevice* InDevice,
					   GLFWwindow* InWindow,
					   bool bInVsync)
	: Context(InContext), RawDevice(InRawDevice), Device(InDevice), Window(InWindow), bVsync(bInVsync)
{
}

FSwapchain::~FSwapchain()
{
	Destroy(false);
}

bool FSwapchain::IsWindowSizeStale() const
{
	int Width = 0;
	int Height = 0;
	glfwGetFramebufferSize(Window, &Width, &Height);
	return static_cast<uint32>(Width) != Extent.width || static_cast<uint32>(Height) != Extent.height;
}

bool FSwapchain::Create()
{
	VkSurfaceCapabilitiesKHR Caps;
	vkGetPhysicalDeviceSurfaceCapabilitiesKHR(Context.GetPhysicalDevice(), Context.GetSurface(), &Caps);

	VkExtent2D NewExtent = Caps.currentExtent;
	if (NewExtent.width == std::numeric_limits<uint32>::max())
	{
		int Width = 0;
		int Height = 0;
		glfwGetFramebufferSize(Window, &Width, &Height);
		NewExtent.width = std::clamp(static_cast<uint32>(Width), Caps.minImageExtent.width, Caps.maxImageExtent.width);
		NewExtent.height =
			std::clamp(static_cast<uint32>(Height), Caps.minImageExtent.height, Caps.maxImageExtent.height);
	}
	if (NewExtent.width == 0 || NewExtent.height == 0)
	{
		return false; // Minimised.
	}

	uint32 FormatCount = 0;
	vkGetPhysicalDeviceSurfaceFormatsKHR(Context.GetPhysicalDevice(), Context.GetSurface(), &FormatCount, nullptr);
	std::vector<VkSurfaceFormatKHR> SurfaceFormats(FormatCount);
	vkGetPhysicalDeviceSurfaceFormatsKHR(
		Context.GetPhysicalDevice(), Context.GetSurface(), &FormatCount, SurfaceFormats.data());

	bool bFound = false;
	FFormatChoice Chosen{};
	VkColorSpaceKHR ColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	for (const FFormatChoice& Candidate : SupportedFormats)
	{
		const auto Match = std::find_if(SurfaceFormats.begin(),
										SurfaceFormats.end(),
										[&](const VkSurfaceFormatKHR& Surface)
										{
											return Surface.format == Candidate.VulkanFormat &&
												   Surface.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
										});
		if (Match != SurfaceFormats.end())
		{
			Chosen = Candidate;
			ColorSpace = Match->colorSpace;
			bFound = true;
			break;
		}
	}
	if (!bFound)
	{
		PP_LOG(Vulkan, Error, "The surface supports none of the engine's backbuffer formats");
		return false;
	}

	uint32 ModeCount = 0;
	vkGetPhysicalDeviceSurfacePresentModesKHR(Context.GetPhysicalDevice(), Context.GetSurface(), &ModeCount, nullptr);
	std::vector<VkPresentModeKHR> Modes(ModeCount);
	vkGetPhysicalDeviceSurfacePresentModesKHR(
		Context.GetPhysicalDevice(), Context.GetSurface(), &ModeCount, Modes.data());
	VkPresentModeKHR PresentMode = VK_PRESENT_MODE_FIFO_KHR; // Always available, vsynced.
	if (!bVsync)
	{
		if (std::find(Modes.begin(), Modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != Modes.end())
		{
			PresentMode = VK_PRESENT_MODE_MAILBOX_KHR;
		}
		else if (std::find(Modes.begin(), Modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != Modes.end())
		{
			PresentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
		}
	}

	uint32 ImageCount = Caps.minImageCount + 1;
	if (Caps.maxImageCount > 0)
	{
		ImageCount = std::min(ImageCount, Caps.maxImageCount);
	}

	const VkImageUsageFlags WantedUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
										  VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

	VkSwapchainCreateInfoKHR Info =
		MakeVulkanStruct<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
	Info.surface = Context.GetSurface();
	Info.minImageCount = ImageCount;
	Info.imageFormat = Chosen.VulkanFormat;
	Info.imageColorSpace = ColorSpace;
	Info.imageExtent = NewExtent;
	Info.imageArrayLayers = 1;
	Info.imageUsage = WantedUsage & Caps.supportedUsageFlags;
	Info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
	Info.preTransform = Caps.currentTransform;
	Info.compositeAlpha = (Caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0
							  ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
							  : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
	Info.presentMode = PresentMode;
	Info.clipped = VK_TRUE;
	Info.oldSwapchain = Handle;

	VkSwapchainKHR NewHandle = VK_NULL_HANDLE;
	const VkResult Result = vkCreateSwapchainKHR(Context.GetDevice(), &Info, nullptr, &NewHandle);
	if (Result != VK_SUCCESS)
	{
		PP_LOG(Vulkan, Error, "vkCreateSwapchainKHR failed (VkResult %d)", static_cast<int>(Result));
		return false;
	}

	// The old swapchain (if any) was handed over as oldSwapchain and can go now.
	Destroy(false);
	Handle = NewHandle;
	Extent = NewExtent;
	Format = Chosen.NvrhiFormat;

	uint32 NumImages = 0;
	vkGetSwapchainImagesKHR(Context.GetDevice(), Handle, &NumImages, nullptr);
	std::vector<VkImage> Images(NumImages);
	vkGetSwapchainImagesKHR(Context.GetDevice(), Handle, &NumImages, Images.data());

	for (uint32 Index = 0; Index < NumImages; ++Index)
	{
		nvrhi::TextureDesc Desc;
		Desc.width = Extent.width;
		Desc.height = Extent.height;
		Desc.format = Format;
		Desc.debugName = "Swapchain Image";
		Desc.isRenderTarget = true;
		Desc.initialState = nvrhi::ResourceStates::Present;
		Desc.keepInitialState = true;

		nvrhi::TextureHandle Texture =
			Device->createHandleForNativeTexture(nvrhi::ObjectTypes::VK_Image, nvrhi::Object(Images[Index]), Desc);
		Framebuffers.push_back(Device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(Texture)));
		Textures.push_back(std::move(Texture));

		VkSemaphoreCreateInfo SemaphoreInfo =
			MakeVulkanStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
		VkSemaphore Acquire = VK_NULL_HANDLE;
		VkSemaphore Present = VK_NULL_HANDLE;
		vkCreateSemaphore(Context.GetDevice(), &SemaphoreInfo, nullptr, &Acquire);
		vkCreateSemaphore(Context.GetDevice(), &SemaphoreInfo, nullptr, &Present);
		AcquireSemaphores.push_back(Acquire);
		PresentSemaphores.push_back(Present);
	}

	// The queries of frames drawn before a rebuild stay pending: Acquire resets them before they are used again.
	for (nvrhi::EventQueryHandle& Query : FrameQueries)
	{
		if (!Query)
		{
			Query = Device->createEventQuery();
		}
	}
	bNeedsRebuild = false;
	return true;
}

void FSwapchain::Destroy(bool bKeepSwapchainHandle)
{
	if (Context.GetDevice() == VK_NULL_HANDLE)
	{
		return;
	}
	vkDeviceWaitIdle(Context.GetDevice());
	Framebuffers.clear();
	Textures.clear();
	for (VkSemaphore Semaphore : AcquireSemaphores)
	{
		vkDestroySemaphore(Context.GetDevice(), Semaphore, nullptr);
	}
	for (VkSemaphore Semaphore : PresentSemaphores)
	{
		vkDestroySemaphore(Context.GetDevice(), Semaphore, nullptr);
	}
	AcquireSemaphores.clear();
	PresentSemaphores.clear();
	bImageAcquired = false;

	if (Handle != VK_NULL_HANDLE && !bKeepSwapchainHandle)
	{
		vkDestroySwapchainKHR(Context.GetDevice(), Handle, nullptr);
		Handle = VK_NULL_HANDLE;
	}
}

bool FSwapchain::Rebuild()
{
	// Create() destroys the previous swapchain after handing it over as oldSwapchain.
	return Create();
}

bool FSwapchain::Acquire()
{
	if (bNeedsRebuild || Handle == VK_NULL_HANDLE || IsWindowSizeStale())
	{
		if (!Rebuild())
		{
			return false;
		}
	}

	const uint32 Slot = FrameCounter % FramesInFlight;
	if (bFrameQueryPending[Slot])
	{
		Device->waitEventQuery(FrameQueries[Slot]);
		Device->resetEventQuery(FrameQueries[Slot]);
		bFrameQueryPending[Slot] = false;
	}

	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		const VkSemaphore AcquireSemaphore = AcquireSemaphores[AcquireCounter % AcquireSemaphores.size()];
		const VkResult Result = vkAcquireNextImageKHR(Context.GetDevice(),
													  Handle,
													  std::numeric_limits<uint64>::max(),
													  AcquireSemaphore,
													  VK_NULL_HANDLE,
													  &ImageIndex);

		if (Result == VK_SUCCESS || Result == VK_SUBOPTIMAL_KHR)
		{
			static_cast<nvrhi::vulkan::IDevice*>(RawDevice)->queueWaitForSemaphore(
				nvrhi::CommandQueue::Graphics, AcquireSemaphore, 0);
			++AcquireCounter;
			bImageAcquired = true;
			bNeedsRebuild = bNeedsRebuild || Result == VK_SUBOPTIMAL_KHR;
			return true;
		}
		if (Result == VK_ERROR_OUT_OF_DATE_KHR)
		{
			if (!Rebuild())
			{
				return false;
			}
			continue;
		}
		PP_LOG(Vulkan, Error, "vkAcquireNextImageKHR failed (VkResult %d)", static_cast<int>(Result));
		return false;
	}
	return false;
}

bool FSwapchain::Present()
{
	if (!bImageAcquired)
	{
		return false;
	}
	bImageAcquired = false;

	nvrhi::vulkan::IDevice* Vulkan = static_cast<nvrhi::vulkan::IDevice*>(RawDevice);
	const VkSemaphore PresentSemaphore = PresentSemaphores[ImageIndex];
	Vulkan->queueSignalSemaphore(nvrhi::CommandQueue::Graphics, PresentSemaphore, 0);
	// Submitting an empty batch flushes the queued semaphore signal.
	RawDevice->executeCommandLists(nullptr, 0);

	VkPresentInfoKHR Info = MakeVulkanStruct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
	Info.waitSemaphoreCount = 1;
	Info.pWaitSemaphores = &PresentSemaphore;
	Info.swapchainCount = 1;
	Info.pSwapchains = &Handle;
	Info.pImageIndices = &ImageIndex;
	const VkResult Result = vkQueuePresentKHR(Context.GetQueue(), &Info);

	const uint32 Slot = FrameCounter % FramesInFlight;
	Device->setEventQuery(FrameQueries[Slot], nvrhi::CommandQueue::Graphics);
	bFrameQueryPending[Slot] = true;
	++FrameCounter;
	Device->runGarbageCollection();

	if (Result == VK_ERROR_OUT_OF_DATE_KHR || Result == VK_SUBOPTIMAL_KHR)
	{
		bNeedsRebuild = true;
		return true;
	}
	if (Result != VK_SUCCESS)
	{
		PP_LOG(Vulkan, Error, "vkQueuePresentKHR failed (VkResult %d)", static_cast<int>(Result));
		return false;
	}
	return true;
}

nvrhi::ITexture* FSwapchain::GetBackBuffer() const
{
	return Textures.empty() ? nullptr : Textures[ImageIndex].Get();
}

nvrhi::IFramebuffer* FSwapchain::GetBackBufferFramebuffer() const
{
	return Framebuffers.empty() ? nullptr : Framebuffers[ImageIndex].Get();
}
