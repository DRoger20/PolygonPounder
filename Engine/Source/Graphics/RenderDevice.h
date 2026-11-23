#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/VulkanContext.h"

#include <nvrhi/nvrhi.h>

#include <memory>
#include <vector>

class FWindow;
class FSwapchain;
class FNvrhiMessageCallback;

struct FRenderDeviceDesc
{
	FVulkanContextDesc Context;

	/** Wraps the NVRHI device in its validation layer and enables Vulkan validation. Use in tests and debug builds. */
	bool bEnableValidation = false;

	bool bVsync = true;
};

/**
 * The engine's graphics device: a Vulkan context plus an NVRHI device, with an optional swapchain when created
 * for a window. Without a window it renders offscreen only, which is what the automated tests use.
 */
class FRenderDevice
{
public:
	/** Returns nullptr (after logging the reason) if no usable Vulkan device exists. */
	static std::unique_ptr<FRenderDevice> Create(const FRenderDeviceDesc& Desc, FWindow* Window = nullptr);

	~FRenderDevice();

	FRenderDevice(const FRenderDevice&) = delete;
	FRenderDevice& operator=(const FRenderDevice&) = delete;

	nvrhi::IDevice* GetDevice() const { return Device; }

	FVulkanContext& GetContext() const { return *Context; }

	const std::string& GetAdapterName() const { return Context->GetAdapterName(); }

	/** Errors reported by NVRHI itself or by Vulkan validation since creation. */
	uint32 GetErrorCount() const;

	/** Creates a colour texture that can be rendered to, sampled and copied from. */
	nvrhi::TextureHandle CreateRenderTarget(uint32 Width, uint32 Height, nvrhi::Format Format, const char* DebugName);

	/** Creates a shader from SPIR-V words. */
	nvrhi::ShaderHandle
	CreateShader(nvrhi::ShaderType Type, const uint32* SpirvWords, size_t SizeInBytes, const char* EntryPoint = "main");

	/**
	 * Copies a 2D texture to CPU memory as tightly packed rows. Blocks until the GPU is done.
	 * Intended for tests and screenshots, not per-frame use.
	 */
	bool ReadbackTexture(nvrhi::ITexture* Texture, std::vector<uint8>& OutPixels);

	// ---- Swapchain (only when created with a window) ----

	bool HasSwapchain() const { return Swapchain != nullptr; }

	/**
	 * Acquires the next backbuffer. Returns false when no frame can be rendered right now (for example the
	 * window is minimised); skip rendering and try again next frame.
	 */
	bool BeginFrame();

	nvrhi::ITexture* GetBackBuffer() const;
	nvrhi::IFramebuffer* GetBackBufferFramebuffer() const;
	nvrhi::Format GetBackBufferFormat() const;

	/** Presents the backbuffer acquired by BeginFrame. */
	bool Present();

private:
	FRenderDevice();

	std::unique_ptr<FNvrhiMessageCallback> MessageCallback;
	std::unique_ptr<FVulkanContext> Context;
	// The raw Vulkan NVRHI device; Device may additionally wrap it in the validation layer.
	nvrhi::DeviceHandle RawDevice;
	nvrhi::DeviceHandle Device;
	std::unique_ptr<FSwapchain> Swapchain;
	FWindow* Window = nullptr;
};
