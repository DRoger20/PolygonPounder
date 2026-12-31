#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/RenderDevice.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <unordered_map>

/**
 * Draws plain triangles in the world over the finished image of a scene, where nothing in it hides them
 * (FRenderView::Overlay). FRenderer makes one when a view first has some.
 */
class FOverlayRenderer
{
public:
	/** Returns nullptr (after logging) if the pipeline resources cannot be created. */
	static std::unique_ptr<FOverlayRenderer> Create(FRenderDevice& Device);

	~FOverlayRenderer();
	FOverlayRenderer(const FOverlayRenderer&) = delete;
	FOverlayRenderer& operator=(const FOverlayRenderer&) = delete;

	/**
	 * Records triangles, three corners each and seen from both sides, into the open CommandList. ColorTarget shows the
	 * scene and Depth, as large as it, is the scene's. Color is authored for display, and its alpha blends it.
	 */
	void Draw(nvrhi::ICommandList& CommandList,
			  nvrhi::ITexture& ColorTarget,
			  nvrhi::ITexture& Depth,
			  const glm::mat4& ViewProjection,
			  std::span<const glm::vec3> Triangles,
			  const glm::vec4& Color);

private:
	explicit FOverlayRenderer(FRenderDevice& InDevice);

	bool Initialize();
	nvrhi::IGraphicsPipeline* GetPipeline(nvrhi::IFramebuffer* Framebuffer);
	bool EnsureVertexBuffer(uint32 NumVertices);

	FRenderDevice& Device;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::BindingSetHandle BindingSet;
	/** By the target's format; the scene's depth always has the same one. */
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> Pipelines;
	nvrhi::BufferHandle VertexBuffer;
};
