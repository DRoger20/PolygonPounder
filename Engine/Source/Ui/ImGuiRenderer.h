#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/RenderDevice.h"

#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <memory>
#include <unordered_map>
#include <vector>

/**
 * Draws Dear ImGui's output with NVRHI into any colour target (a swapchain backbuffer or an offscreen render target),
 * blending over what the target already holds. It serves ImGui's texture requests
 * (ImGuiBackendFlags_RendererHasTextures): the font atlas is created, updated and destroyed as ImGui asks. Any other
 * texture, such as the scene a viewport renders, is shown with ImGui::Image(FImGuiRenderer::GetTextureId(Texture),
 * Size); it must stay alive until the frame that shows it has been rendered.
 *
 * The renderer attaches to the ImGui context that is current when it is created, one renderer per context, and must be
 * destroyed while that context still exists (FUiContext takes care of both).
 */
class FImGuiRenderer
{
public:
	/** Returns nullptr (after logging why) if there is no current ImGui context or the GPU resources fail. */
	static std::unique_ptr<FImGuiRenderer> Create(FRenderDevice& Device);

	/** Releases its textures (telling ImGui they are gone, so another renderer can recreate them) and detaches. */
	~FImGuiRenderer();

	FImGuiRenderer(const FImGuiRenderer&) = delete;
	FImGuiRenderer& operator=(const FImGuiRenderer&) = delete;

	/**
	 * Serves the frame's texture requests, then draws it into Target, whose size should be the display size times the
	 * framebuffer scale. Does nothing but the texture work for an empty frame or a null DrawData.
	 */
	void Render(ImDrawData* DrawData, nvrhi::ITexture* Target);

	/** The ImGui texture id for an NVRHI texture, for ImGui::Image and draw lists. */
	static ImTextureID GetTextureId(nvrhi::ITexture* Texture);

	/**
	 * The format of an image with 8 bits per colour, as it is to look on the screen, that is shown in a user interface
	 * drawn to a target of TargetFormat: an sRGB target needs an sRGB image, since drawing decodes the one and encodes
	 * the other.
	 */
	static nvrhi::Format GetImageFormat(nvrhi::Format TargetFormat);

	/** Textures created for ImGui's own requests (the font atlas). */
	uint32 GetNumManagedTextures() const { return static_cast<uint32>(ManagedTextures.size()); }

private:
	explicit FImGuiRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

	bool Initialize();
	void UpdateTexture(ImTextureData& Texture);
	nvrhi::IGraphicsPipeline* GetPipeline(nvrhi::IFramebuffer* Framebuffer);
	nvrhi::IBindingSet* GetBindingSet(ImTextureID Id);
	bool EnsureBuffers(size_t NumVertices, size_t NumIndices);

	static_assert(4 % sizeof(ImDrawIdx) == 0, "Indices are padded to whole 4-byte words");
	static constexpr size_t IndicesPerWord = 4 / sizeof(ImDrawIdx);

	struct FCachedBindingSet
	{
		nvrhi::BindingSetHandle BindingSet;
		uint64 LastUsedFrame = 0;
	};

	FRenderDevice& Device;
	ImGuiContext* Context = nullptr;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::SamplerHandle Sampler;
	nvrhi::CommandListHandle CommandList;
	nvrhi::BufferHandle VertexBuffer;
	nvrhi::BufferHandle IndexBuffer;
	/** Every draw list's indices of a frame, padded to whole 4-byte words, written to the index buffer at once. */
	std::vector<ImDrawIdx> Indices;
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> Pipelines;
	std::unordered_map<ImTextureData*, nvrhi::TextureHandle> ManagedTextures;
	std::unordered_map<ImTextureID, FCachedBindingSet> BindingSets;
	uint64 FrameNumber = 0;
};
