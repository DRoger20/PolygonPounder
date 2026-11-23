#include "Graphics/Renderer.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"

#include "Mesh_frag.spv.h"
#include "Mesh_vert.spv.h"
#include "Fullscreen_vert.spv.h"
#include "Tonemap_frag.spv.h"

#include <nvrhi/utils.h>

#include <cstddef>

namespace
{
// Must match the FView uniform block in Mesh.vert / Mesh.frag (std140).
struct FViewConstants
{
	glm::mat4 ViewProjection;
	glm::vec4 LightDirection;
	glm::vec4 LightColor;
	glm::vec4 AmbientColor;
	glm::vec4 CameraPosition;
};

// Must match the FObject push constant block.
struct FObjectConstants
{
	glm::mat4 Model;
	glm::vec4 BaseColor;
	glm::vec4 UVTransform; // xy: UV scale
	glm::vec4 Material;	   // x: metallic, y: roughness
};

static_assert(sizeof(FViewConstants) == 128, "FViewConstants must match the std140 layout in the shaders");
static_assert(sizeof(FObjectConstants) == 112, "FObjectConstants must match the push constant block");
static_assert(sizeof(FObjectConstants) <= 128, "Push constants beyond 128 bytes are not guaranteed to exist");

constexpr nvrhi::Format DepthFormat = nvrhi::Format::D32;
constexpr nvrhi::Format HdrFormat = nvrhi::Format::RGBA16_FLOAT;

// Must match the FTonemap push constant block in Tonemap.frag.
struct FTonemapConstants
{
	float Exposure;
	uint32 Mode;
	uint32 bEncodeSRGB;
	uint32 Padding;
};

bool IsSRGBFormat(nvrhi::Format Format)
{
	return Format == nvrhi::Format::SRGBA8_UNORM || Format == nvrhi::Format::SBGRA8_UNORM;
}

struct FDrawItem
{
	FEntity Entity;
	FMeshId MeshId;
	FTextureId TextureId;
	glm::vec4 BaseColor;
	glm::vec2 UVScale;
	float Metallic;
	float Roughness;
};
} // namespace

FRenderer::FRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

FRenderer::~FRenderer()
{
	if (Device.GetDevice() != nullptr)
	{
		Device.GetDevice()->waitForIdle();
	}
}

std::unique_ptr<FRenderer> FRenderer::Create(FRenderDevice& InDevice)
{
	std::unique_ptr<FRenderer> Renderer(new FRenderer(InDevice));
	if (!Renderer->Initialize())
	{
		return nullptr;
	}
	return Renderer;
}

bool FRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();

	VertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Mesh_vert_spv, sizeof(Mesh_vert_spv));
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Mesh_frag_spv, sizeof(Mesh_frag_spv));
	if (!VertexShader || !PixelShader)
	{
		PP_LOG(Renderer, Error, "Failed to create the mesh shaders");
		return false;
	}

	const nvrhi::VertexAttributeDesc Attributes[] = {
		nvrhi::VertexAttributeDesc()
			.setName("POSITION")
			.setFormat(nvrhi::Format::RGB32_FLOAT)
			.setOffset(offsetof(FVertex, Position))
			.setElementStride(sizeof(FVertex)),
		nvrhi::VertexAttributeDesc()
			.setName("NORMAL")
			.setFormat(nvrhi::Format::RGB32_FLOAT)
			.setOffset(offsetof(FVertex, Normal))
			.setElementStride(sizeof(FVertex)),
		nvrhi::VertexAttributeDesc()
			.setName("TEXCOORD")
			.setFormat(nvrhi::Format::RG32_FLOAT)
			.setOffset(offsetof(FVertex, UV))
			.setElementStride(sizeof(FVertex)),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, 3, VertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(1, sizeof(FObjectConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);

	ViewConstants = NvDevice->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
		static_cast<uint32_t>(sizeof(FViewConstants)), "View Constants", 16));

	Sampler = NvDevice->createSampler(nvrhi::SamplerDesc()
										  .setAllFilters(true)
										  .setAllAddressModes(nvrhi::SamplerAddressMode::Wrap)
										  .setMaxAnisotropy(1.0f));

	ClampSampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));

	FullscreenVertexShader =
		Device.CreateShader(nvrhi::ShaderType::Vertex, Fullscreen_vert_spv, sizeof(Fullscreen_vert_spv));
	TonemapPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Tonemap_frag_spv, sizeof(Tonemap_frag_spv));
	nvrhi::BindingLayoutDesc TonemapLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FTonemapConstants)));
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	TonemapBindingLayout = NvDevice->createBindingLayout(TonemapLayoutDesc);
	if (!FullscreenVertexShader || !TonemapPixelShader || !TonemapBindingLayout || !ClampSampler)
	{
		PP_LOG(Renderer, Error, "Failed to create the tonemap resources");
		return false;
	}

	CommandList = NvDevice->createCommandList();
	if (!InputLayout || !BindingLayout || !ViewConstants || !Sampler || !CommandList)
	{
		return false;
	}

	WhiteTexture = UploadTexture(FImageData::CreateSolid(1, 1, FColor8{255, 255, 255, 255}), false, false, "White");
	return WhiteTexture.Texture && WhiteTexture.BindingSet;
}

FRenderer::FGpuTexture
FRenderer::UploadTexture(const FImageData& Image, bool bGenerateMips, bool bSRGB, const char* DebugName)
{
	FGpuTexture Result;
	nvrhi::IDevice* NvDevice = Device.GetDevice();

	std::vector<FImageData> Mips;
	if (bGenerateMips)
	{
		Mips = GenerateMipChain(Image);
	}

	nvrhi::TextureDesc Desc;
	Desc.width = Image.Width;
	Desc.height = Image.Height;
	Desc.mipLevels = static_cast<uint32>(Mips.size()) + 1;
	Desc.format = bSRGB ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
	Desc.debugName = DebugName;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Result.Texture = NvDevice->createTexture(Desc);
	if (!Result.Texture)
	{
		return Result;
	}

	CommandList->open();
	CommandList->writeTexture(Result.Texture, 0, 0, Image.Pixels.data(), static_cast<size_t>(Image.Width) * 4);
	for (uint32 Level = 0; Level < Mips.size(); ++Level)
	{
		CommandList->writeTexture(
			Result.Texture, 0, Level + 1, Mips[Level].Pixels.data(), static_cast<size_t>(Mips[Level].Width) * 4);
	}
	CommandList->close();
	NvDevice->executeCommandList(CommandList);

	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, ViewConstants));
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(1, sizeof(FObjectConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Result.Texture));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
	Result.BindingSet = NvDevice->createBindingSet(SetDesc, BindingLayout);
	return Result;
}

FTextureId FRenderer::CreateTexture(const FImageData& Image, bool bGenerateMips, bool bSRGB)
{
	if (!Image.IsValid())
	{
		PP_LOG(Renderer, Error, "CreateTexture called with an invalid image");
		return InvalidTextureId;
	}
	FGpuTexture Texture = UploadTexture(Image, bGenerateMips, bSRGB, "Texture");
	if (!Texture.Texture || !Texture.BindingSet)
	{
		return InvalidTextureId;
	}
	Textures.push_back(std::move(Texture));
	return static_cast<FTextureId>(Textures.size() - 1);
}

bool FRenderer::IsValidTexture(FTextureId Id) const
{
	return Id < Textures.size();
}

FMeshId FRenderer::CreateMesh(const FMeshData& Data)
{
	if (!Data.IsValid())
	{
		PP_LOG(Renderer, Error, "CreateMesh called with invalid mesh data");
		return InvalidMeshId;
	}
	nvrhi::IDevice* NvDevice = Device.GetDevice();

	FGpuMesh Mesh;
	Mesh.IndexCount = static_cast<uint32>(Data.Indices.size());

	nvrhi::BufferDesc VertexDesc;
	VertexDesc.byteSize = Data.Vertices.size() * sizeof(FVertex);
	VertexDesc.isVertexBuffer = true;
	VertexDesc.debugName = "Mesh Vertices";
	VertexDesc.initialState = nvrhi::ResourceStates::VertexBuffer;
	VertexDesc.keepInitialState = true;
	Mesh.VertexBuffer = NvDevice->createBuffer(VertexDesc);

	nvrhi::BufferDesc IndexDesc;
	IndexDesc.byteSize = Data.Indices.size() * sizeof(uint32);
	IndexDesc.isIndexBuffer = true;
	IndexDesc.debugName = "Mesh Indices";
	IndexDesc.initialState = nvrhi::ResourceStates::IndexBuffer;
	IndexDesc.keepInitialState = true;
	Mesh.IndexBuffer = NvDevice->createBuffer(IndexDesc);

	if (!Mesh.VertexBuffer || !Mesh.IndexBuffer)
	{
		return InvalidMeshId;
	}

	CommandList->open();
	CommandList->writeBuffer(Mesh.VertexBuffer, Data.Vertices.data(), VertexDesc.byteSize);
	CommandList->writeBuffer(Mesh.IndexBuffer, Data.Indices.data(), IndexDesc.byteSize);
	CommandList->close();
	NvDevice->executeCommandList(CommandList);

	Meshes.push_back(std::move(Mesh));
	return static_cast<FMeshId>(Meshes.size() - 1);
}

bool FRenderer::IsValidMesh(FMeshId Id) const
{
	return Id < Meshes.size();
}

bool FRenderer::EnsureDepthTexture(uint32 Width, uint32 Height)
{
	if (DepthTexture && DepthTexture->getDesc().width == Width && DepthTexture->getDesc().height == Height)
	{
		return true;
	}
	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = DepthFormat;
	Desc.debugName = "Scene Depth";
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::DepthWrite;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(1.0f));
	Desc.useClearValue = true;
	DepthTexture = Device.GetDevice()->createTexture(Desc);
	return DepthTexture != nullptr;
}

bool FRenderer::EnsureHdrTexture(uint32 Width, uint32 Height)
{
	if (HdrTexture && HdrTexture->getDesc().width == Width && HdrTexture->getDesc().height == Height)
	{
		return true;
	}
	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = HdrFormat;
	Desc.debugName = "Scene HDR Colour";
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(0.0f));
	Desc.useClearValue = true;
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	HdrTexture = NvDevice->createTexture(Desc);
	if (!HdrTexture)
	{
		return false;
	}
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FTonemapConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, HdrTexture));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, ClampSampler));
	TonemapBindingSet = NvDevice->createBindingSet(SetDesc, TonemapBindingLayout);
	return TonemapBindingSet != nullptr;
}

nvrhi::IGraphicsPipeline* FRenderer::GetTonemapPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const uint32 Key = static_cast<uint32>(Info.colorFormats[0]);
	const auto Found = TonemapPipelines.find(Key);
	if (Found != TonemapPipelines.end())
	{
		return Found->second;
	}

	nvrhi::GraphicsPipelineDesc Desc;
	Desc.VS = FullscreenVertexShader;
	Desc.PS = TonemapPixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {TonemapBindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	Desc.renderState.depthStencilState.depthTestEnable = false;
	Desc.renderState.depthStencilState.depthWriteEnable = false;

	nvrhi::GraphicsPipelineHandle Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the tonemap pipeline");
		return nullptr;
	}
	return TonemapPipelines.emplace(Key, std::move(Pipeline)).first->second;
}

nvrhi::IGraphicsPipeline* FRenderer::GetPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const uint32 Key = static_cast<uint32>(Info.colorFormats[0]);
	const auto Found = Pipelines.find(Key);
	if (Found != Pipelines.end())
	{
		return Found->second;
	}

	nvrhi::GraphicsPipelineDesc Desc;
	Desc.inputLayout = InputLayout;
	Desc.VS = VertexShader;
	Desc.PS = PixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {BindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::Back;
	Desc.renderState.rasterState.frontCounterClockwise = true;
	Desc.renderState.depthStencilState.depthTestEnable = true;
	Desc.renderState.depthStencilState.depthWriteEnable = true;
	Desc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::Less;

	nvrhi::GraphicsPipelineHandle Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the mesh pipeline");
		return nullptr;
	}
	return Pipelines.emplace(Key, std::move(Pipeline)).first->second;
}

bool FRenderer::Render(const FScene& Scene, nvrhi::ITexture* ColorTarget)
{
	if (ColorTarget == nullptr)
	{
		return false;
	}
	const nvrhi::TextureDesc& TargetDesc = ColorTarget->getDesc();
	if (!TargetDesc.isRenderTarget || TargetDesc.dimension != nvrhi::TextureDimension::Texture2D)
	{
		PP_LOG(Renderer, Error, "Render target must be a 2D render target texture");
		return false;
	}

	const FRegistry& Registry = Scene.GetRegistry();

	FEntity CameraEntity = NullEntity;
	FCameraComponent Camera;
	Registry.ForEach<FCameraComponent>(
		[&](FEntity Entity, const FCameraComponent& Component)
		{
			if (CameraEntity.IsNull())
			{
				CameraEntity = Entity;
				Camera = Component;
			}
		});

	nvrhi::IDevice* NvDevice = Device.GetDevice();

	if (CameraEntity.IsNull())
	{
		CommandList->open();
		CommandList->clearTextureFloat(ColorTarget, nvrhi::AllSubresources, nvrhi::Color(0.05f, 0.06f, 0.08f, 1.0f));
		CommandList->close();
		NvDevice->executeCommandList(CommandList);
		return false;
	}

	if (!EnsureDepthTexture(TargetDesc.width, TargetDesc.height) ||
		!EnsureHdrTexture(TargetDesc.width, TargetDesc.height))
	{
		return false;
	}
	nvrhi::FramebufferHandle Framebuffer = NvDevice->createFramebuffer(
		nvrhi::FramebufferDesc().addColorAttachment(HdrTexture).setDepthAttachment(DepthTexture));
	nvrhi::FramebufferHandle TargetFramebuffer =
		NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(ColorTarget));
	nvrhi::IGraphicsPipeline* TonemapPipeline = GetTonemapPipeline(TargetFramebuffer);
	if (TonemapPipeline == nullptr)
	{
		return false;
	}
	nvrhi::IGraphicsPipeline* Pipeline = GetPipeline(Framebuffer);
	if (Pipeline == nullptr)
	{
		return false;
	}

	// ---- Per view data ----
	const float Aspect = static_cast<float>(TargetDesc.width) / static_cast<float>(TargetDesc.height);
	const glm::mat4 View = glm::inverse(Scene.GetWorldMatrix(CameraEntity));

	FViewConstants ViewData{};
	ViewData.ViewProjection = Camera.GetProjectionMatrix(Aspect) * View;
	ViewData.CameraPosition = glm::vec4(glm::vec3(Scene.GetWorldMatrix(CameraEntity)[3]), 1.0f);
	ViewData.AmbientColor = glm::vec4(AmbientColor, 1.0f);
	ViewData.LightDirection = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
	ViewData.LightColor = glm::vec4(0.0f);
	bool bFoundLight = false;
	Registry.ForEach<FDirectionalLightComponent>(
		[&](FEntity Entity, const FDirectionalLightComponent& Light)
		{
			if (!bFoundLight)
			{
				bFoundLight = true;
				const glm::vec3 Forward = glm::normalize(glm::mat3(Scene.GetWorldMatrix(Entity)) * glm::vec3(0, 0, -1));
				ViewData.LightDirection = glm::vec4(Forward, 0.0f);
				ViewData.LightColor = glm::vec4(Light.Color * Light.Intensity, 1.0f);
			}
		});

	std::vector<FDrawItem> Draws;
	Registry.ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent& MeshRenderer)
		{
			if (IsValidMesh(MeshRenderer.MeshId))
			{
				Draws.push_back({Entity,
								 MeshRenderer.MeshId,
								 MeshRenderer.TextureId,
								 MeshRenderer.BaseColor,
								 MeshRenderer.UVScale,
								 MeshRenderer.Metallic,
								 MeshRenderer.Roughness});
			}
		});

	// ---- Record ----
	CommandList->open();
	CommandList->writeBuffer(ViewConstants, &ViewData, sizeof(ViewData));
	CommandList->clearTextureFloat(
		HdrTexture,
		nvrhi::AllSubresources,
		nvrhi::Color(Camera.ClearColor.r, Camera.ClearColor.g, Camera.ClearColor.b, Camera.ClearColor.a));
	CommandList->clearDepthStencilTexture(DepthTexture, nvrhi::AllSubresources, true, 1.0f, false, 0);

	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));

	for (const FDrawItem& Draw : Draws)
	{
		const FGpuMesh& Mesh = Meshes[Draw.MeshId];
		State.bindings = {IsValidTexture(Draw.TextureId) ? Textures[Draw.TextureId].BindingSet
														 : WhiteTexture.BindingSet};
		State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
		State.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
		CommandList->setGraphicsState(State);

		FObjectConstants Object{};
		Object.Model = Scene.GetWorldMatrix(Draw.Entity);
		Object.BaseColor = Draw.BaseColor;
		Object.UVTransform = glm::vec4(Draw.UVScale, 0.0f, 0.0f);
		Object.Material = glm::vec4(Draw.Metallic, Draw.Roughness, 0.0f, 0.0f);
		CommandList->setPushConstants(&Object, sizeof(Object));

		nvrhi::DrawArguments Args;
		Args.vertexCount = Mesh.IndexCount;
		CommandList->drawIndexed(Args);
	}

	// ---- Tone map the HDR scene colour into the caller's target ----
	nvrhi::GraphicsState TonemapState;
	TonemapState.pipeline = TonemapPipeline;
	TonemapState.framebuffer = TargetFramebuffer;
	TonemapState.bindings = {TonemapBindingSet};
	TonemapState.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));
	CommandList->setGraphicsState(TonemapState);

	FTonemapConstants TonemapData{};
	TonemapData.Exposure = Tonemap.Exposure;
	TonemapData.Mode = static_cast<uint32>(Tonemap.Mode);
	TonemapData.bEncodeSRGB = (Tonemap.Mode != ETonemapper::Linear && !IsSRGBFormat(TargetDesc.format)) ? 1u : 0u;
	CommandList->setPushConstants(&TonemapData, sizeof(TonemapData));
	nvrhi::DrawArguments FullscreenArgs;
	FullscreenArgs.vertexCount = 3;
	CommandList->draw(FullscreenArgs);

	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return true;
}
