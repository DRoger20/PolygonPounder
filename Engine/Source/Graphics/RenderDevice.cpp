#include "Graphics/RenderDevice.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Graphics/Swapchain.h"
#include "Platform/Window.h"

#include <nvrhi/utils.h>
#include <nvrhi/validation.h>
#include <nvrhi/vulkan.h>

#include <atomic>
#include <cstring>

// NVRHI loads Vulkan entry points through Vulkan-Hpp's dynamic dispatcher. For static NVRHI builds the dispatcher's
// storage must be defined exactly once in the final program. It lives here (not in a file of its own) because
// the linker only pulls static library members that something references, and this file is always referenced.
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <vulkan/vulkan.hpp>

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

/** Routes NVRHI messages into the engine log and counts errors. */
class FNvrhiMessageCallback final : public nvrhi::IMessageCallback
{
public:
	void message(nvrhi::MessageSeverity Severity, const char* Text) override
	{
		switch (Severity)
		{
			case nvrhi::MessageSeverity::Info:
				PP_LOG(NVRHI, Log, "%s", Text);
				break;
			case nvrhi::MessageSeverity::Warning:
				PP_LOG(NVRHI, Warning, "%s", Text);
				break;
			case nvrhi::MessageSeverity::Error:
			case nvrhi::MessageSeverity::Fatal:
				ErrorCount.fetch_add(1);
				PP_LOG(NVRHI, Error, "%s", Text);
				break;
		}
	}

	std::atomic<uint32> ErrorCount{0};
};

FRenderDevice::FRenderDevice() = default;

FRenderDevice::~FRenderDevice()
{
	if (Device)
	{
		Device->waitForIdle();
	}
	Swapchain.reset();
	for (nvrhi::EventQueryHandle& Query : OffscreenFrameQueries)
	{
		Query = nullptr;
	}
	Device = nullptr;
	RawDevice = nullptr;
	Context.reset();
}

std::unique_ptr<FRenderDevice> FRenderDevice::Create(const FRenderDeviceDesc& Desc, FWindow* Window)
{
	std::unique_ptr<FRenderDevice> Result(new FRenderDevice());
	Result->Window = Window;
	Result->MessageCallback = std::make_unique<FNvrhiMessageCallback>();

	FVulkanContextDesc ContextDesc = Desc.Context;
	ContextDesc.bEnableValidation = ContextDesc.bEnableValidation || Desc.bEnableValidation;
	Result->Context = FVulkanContext::Create(ContextDesc, Window != nullptr ? Window->GetNativeHandle() : nullptr);
	if (!Result->Context)
	{
		return nullptr;
	}
	const FVulkanContext& Context = *Result->Context;

	// Static NVRHI builds expect the application to load the Vulkan entry points into the shared dispatcher.
	VULKAN_HPP_DEFAULT_DISPATCHER.init(Context.GetInstance(), &vkGetInstanceProcAddr, Context.GetDevice());

	nvrhi::vulkan::DeviceDesc DeviceDesc{};
	DeviceDesc.errorCB = Result->MessageCallback.get();
	DeviceDesc.instance = Context.GetInstance();
	DeviceDesc.physicalDevice = Context.GetPhysicalDevice();
	DeviceDesc.device = Context.GetDevice();
	DeviceDesc.graphicsQueue = Context.GetQueue();
	DeviceDesc.graphicsQueueIndex = static_cast<int>(Context.GetQueueFamilyIndex());
	DeviceDesc.instanceExtensions = const_cast<const char**>(Context.GetEnabledInstanceExtensions().data());
	DeviceDesc.numInstanceExtensions = Context.GetEnabledInstanceExtensions().size();
	DeviceDesc.deviceExtensions = const_cast<const char**>(Context.GetEnabledDeviceExtensions().data());
	DeviceDesc.numDeviceExtensions = Context.GetEnabledDeviceExtensions().size();
	DeviceDesc.bufferDeviceAddressSupported = Context.IsBufferDeviceAddressEnabled();

	Result->RawDevice = nvrhi::vulkan::createDevice(DeviceDesc);
	if (!Result->RawDevice)
	{
		PP_LOG(Graphics, Error, "Failed to create the NVRHI Vulkan device");
		return nullptr;
	}
	Result->Device = Result->RawDevice;
	if (Desc.bEnableValidation)
	{
		Result->Device = nvrhi::validation::createValidationLayer(Result->RawDevice);
	}

	if (Window != nullptr)
	{
		Result->Swapchain = std::make_unique<FSwapchain>(
			*Result->Context, Result->RawDevice, Result->Device, Window->GetNativeHandle(), Desc.bVsync);
		if (!Result->Swapchain->Create())
		{
			PP_LOG(Graphics, Error, "Failed to create the swapchain");
			return nullptr;
		}
	}
	return Result;
}

uint32 FRenderDevice::GetSupportedSampleCount(uint32 MaxSamples) const
{
	VkPhysicalDeviceProperties Properties;
	vkGetPhysicalDeviceProperties(Context->GetPhysicalDevice(), &Properties);
	const VkPhysicalDeviceLimits& Limits = Properties.limits;
	// Bit N stands for a count of N.
	const VkSampleCountFlags Supported = Limits.framebufferColorSampleCounts & Limits.framebufferDepthSampleCounts &
										 Limits.sampledImageColorSampleCounts & Limits.sampledImageDepthSampleCounts;
	for (const uint32 NumSamples : {8u, 4u, 2u})
	{
		if (NumSamples <= MaxSamples && (Supported & NumSamples) != 0)
		{
			return NumSamples;
		}
	}
	return 1;
}

uint32 FRenderDevice::GetErrorCount() const
{
	return MessageCallback->ErrorCount.load() + Context->GetValidationErrorCount();
}

nvrhi::TextureHandle
FRenderDevice::CreateRenderTarget(uint32 Width, uint32 Height, nvrhi::Format Format, const char* DebugName)
{
	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = Format;
	Desc.debugName = DebugName;
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::RenderTarget;
	Desc.keepInitialState = true;
	return Device->createTexture(Desc);
}

nvrhi::ShaderHandle FRenderDevice::CreateShader(nvrhi::ShaderType Type,
												const uint32* SpirvWords,
												size_t SizeInBytes,
												const char* EntryPoint)
{
	nvrhi::ShaderDesc Desc;
	Desc.setShaderType(Type).setEntryName(EntryPoint);
	return Device->createShader(Desc, SpirvWords, SizeInBytes);
}

bool FRenderDevice::ReadbackTexture(nvrhi::ITexture* Texture, std::vector<uint8>& OutPixels)
{
	if (Texture == nullptr)
	{
		return false;
	}
	const nvrhi::TextureDesc& Desc = Texture->getDesc();
	const nvrhi::FormatInfo& FormatInfo = nvrhi::getFormatInfo(Desc.format);
	if (FormatInfo.blockSize != 1 || Desc.dimension != nvrhi::TextureDimension::Texture2D)
	{
		PP_LOG(Graphics, Error, "ReadbackTexture only supports uncompressed 2D textures");
		return false;
	}

	nvrhi::TextureDesc StagingDesc;
	StagingDesc.width = Desc.width;
	StagingDesc.height = Desc.height;
	StagingDesc.format = Desc.format;
	StagingDesc.debugName = "Readback Staging";
	nvrhi::StagingTextureHandle Staging = Device->createStagingTexture(StagingDesc, nvrhi::CpuAccessMode::Read);
	if (!Staging)
	{
		return false;
	}

	nvrhi::CommandListHandle CommandList = Device->createCommandList();
	CommandList->open();
	CommandList->copyTexture(Staging, nvrhi::TextureSlice{}, Texture, nvrhi::TextureSlice{});
	CommandList->close();
	Device->executeCommandList(CommandList);
	Device->waitForIdle();

	size_t RowPitch = 0;
	const void* Mapped =
		Device->mapStagingTexture(Staging, nvrhi::TextureSlice{}, nvrhi::CpuAccessMode::Read, &RowPitch);
	if (Mapped == nullptr)
	{
		return false;
	}

	const size_t RowBytes = static_cast<size_t>(Desc.width) * FormatInfo.bytesPerBlock;
	OutPixels.resize(RowBytes * Desc.height);
	for (uint32 Row = 0; Row < Desc.height; ++Row)
	{
		std::memcpy(OutPixels.data() + Row * RowBytes, static_cast<const uint8*>(Mapped) + Row * RowPitch, RowBytes);
	}
	Device->unmapStagingTexture(Staging);
	return true;
}

bool FRenderDevice::BeginFrame()
{
	return Swapchain != nullptr && Swapchain->Acquire();
}

nvrhi::ITexture* FRenderDevice::GetBackBuffer() const
{
	return Swapchain != nullptr ? Swapchain->GetBackBuffer() : nullptr;
}

nvrhi::IFramebuffer* FRenderDevice::GetBackBufferFramebuffer() const
{
	return Swapchain != nullptr ? Swapchain->GetBackBufferFramebuffer() : nullptr;
}

nvrhi::Format FRenderDevice::GetBackBufferFormat() const
{
	return Swapchain != nullptr ? Swapchain->GetFormat() : nvrhi::Format::UNKNOWN;
}

bool FRenderDevice::Present()
{
	return Swapchain != nullptr && Swapchain->Present();
}

void FRenderDevice::EndOffscreenFrame()
{
	const uint32 Slot = static_cast<uint32>(OffscreenFrameCounter % OffscreenFramesInFlight);
	nvrhi::EventQueryHandle& Query = OffscreenFrameQueries[Slot];
	if (!Query)
	{
		Query = Device->createEventQuery();
	}
	// The frame that used this slot before must be done before another one is queued behind it.
	if (bOffscreenQueryPending[Slot])
	{
		Device->waitEventQuery(Query);
		Device->resetEventQuery(Query);
	}
	Device->setEventQuery(Query, nvrhi::CommandQueue::Graphics);
	bOffscreenQueryPending[Slot] = true;
	++OffscreenFrameCounter;
	Device->runGarbageCollection();
}
