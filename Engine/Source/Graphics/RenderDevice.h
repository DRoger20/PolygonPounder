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

	/**
	 * How many samples a pixel of a render target and its depth buffer can have to be drawn to and then read by
	 * shaders: the most of 1, 2, 4 and 8 that the device supports and that are not more than MaxSamples. Every device
	 * can do 4.
	 */
	uint32 GetSupportedSampleCount(uint32 MaxSamples) const;

	/** The largest anisotropy a texture filter can have: 1 if the device can do none. */
	float GetMaxAnisotropy() const { return Context->GetMaxAnisotropy(); }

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

	// ---- Offscreen frames ----

	/**
	 * Ends a frame rendered without the swapchain (tests, screenshots, the editor's offscreen mode), as Present ends a
	 * swapchain frame: waits until at most OffscreenFramesInFlight such frames are unfinished on the GPU, then frees
	 * what the finished ones used. Rendering frame after frame offscreen without it exhausts per frame resources (each
	 * volatile constant buffer has a limited number of versions in flight).
	 */
	void EndOffscreenFrame();

	static constexpr uint32 OffscreenFramesInFlight = 2;

private:
	FRenderDevice();

	std::unique_ptr<FNvrhiMessageCallback> MessageCallback;
	std::unique_ptr<FVulkanContext> Context;
	// The raw Vulkan NVRHI device; Device may additionally wrap it in the validation layer.
	nvrhi::DeviceHandle RawDevice;
	nvrhi::DeviceHandle Device;
	std::unique_ptr<FSwapchain> Swapchain;
	FWindow* Window = nullptr;
	nvrhi::EventQueryHandle OffscreenFrameQueries[OffscreenFramesInFlight];
	bool bOffscreenQueryPending[OffscreenFramesInFlight] = {};
	uint64 OffscreenFrameCounter = 0;
};
