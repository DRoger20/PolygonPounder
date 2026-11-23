#pragma once

#include "Core/Components.h"
#include "Core/ImageData.h"
#include "Core/MeshData.h"
#include "Core/Scene.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <memory>
#include <unordered_map>
#include <vector>

/**
 * Forward renderer: draws every FMeshRendererComponent as seen by the first FCameraComponent, with depth testing,
 * one directional light and a constant ambient term.
 */
class FRenderer
{
public:
	/** Returns nullptr (after logging) if the pipeline resources cannot be created. */
	static std::unique_ptr<FRenderer> Create(FRenderDevice& InDevice);

	~FRenderer();

	FRenderer(const FRenderer&) = delete;
	FRenderer& operator=(const FRenderer&) = delete;

	/** Uploads a mesh and returns its id, or InvalidMeshId if the data is invalid. */
	FMeshId CreateMesh(const FMeshData& Data);

	bool IsValidMesh(FMeshId Id) const;
	uint32 GetNumMeshes() const { return static_cast<uint32>(Meshes.size()); }

	/**
	 * Uploads an image as a sampled 2D texture and returns its id, or InvalidTextureId if the image is invalid.
	 * bGenerateMips builds a full mip chain on the CPU. bSRGB marks the data as sRGB encoded so sampling
	 * converts it to linear.
	 */
	FTextureId CreateTexture(const FImageData& Image, bool bGenerateMips = true, bool bSRGB = false);

	bool IsValidTexture(FTextureId Id) const;
	uint32 GetNumTextures() const { return static_cast<uint32>(Textures.size()); }

	/**
	 * Renders the scene into ColorTarget (a 2D render target). The depth buffer is managed internally and resized to
	 * match. Returns false if the target is unusable (nothing is drawn) or the scene has no camera (the target is
	 * cleared to a neutral colour so a presented frame is never garbage).
	 */
	bool Render(const FScene& Scene, nvrhi::ITexture* ColorTarget);

	/** Constant ambient light added to every surface. */
	void SetAmbientColor(const glm::vec3& NewAmbient) { AmbientColor = NewAmbient; }

private:
	explicit FRenderer(FRenderDevice& InDevice);

	struct FGpuMesh
	{
		nvrhi::BufferHandle VertexBuffer;
		nvrhi::BufferHandle IndexBuffer;
		uint32 IndexCount = 0;
	};

	/** A sampled texture together with the binding set that exposes it (and the view constants) to the shaders. */
	struct FGpuTexture
	{
		nvrhi::TextureHandle Texture;
		nvrhi::BindingSetHandle BindingSet;
	};

	bool Initialize();
	FGpuTexture UploadTexture(const FImageData& Image, bool bGenerateMips, bool bSRGB, const char* DebugName);
	nvrhi::IGraphicsPipeline* GetPipeline(nvrhi::IFramebuffer* Framebuffer);
	bool EnsureDepthTexture(uint32 Width, uint32 Height);

	FRenderDevice& Device;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::SamplerHandle Sampler;
	FGpuTexture WhiteTexture;
	std::vector<FGpuTexture> Textures;
	nvrhi::BufferHandle ViewConstants;
	nvrhi::CommandListHandle CommandList;
	nvrhi::TextureHandle DepthTexture;
	// Pipelines depend on the colour format of the target, so cache one per format.
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> Pipelines;
	std::vector<FGpuMesh> Meshes;
	glm::vec3 AmbientColor{0.08f};
};
