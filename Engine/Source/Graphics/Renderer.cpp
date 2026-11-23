#include "Graphics/Renderer.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"

#include "Mesh_frag.spv.h"
#include "Mesh_vert.spv.h"
#include "Shadow_vert.spv.h"
#include "Sky_frag.spv.h"
#include "Fullscreen_vert.spv.h"
#include "Tonemap_frag.spv.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <nvrhi/utils.h>

#include <algorithm>

#include <cmath>
#include <cstddef>
#include <limits>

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
	glm::mat4 InverseViewProjection;
	glm::vec4 EnvironmentParams; // x: intensity, y: highest mip, z: 1 when an environment is bound
	glm::vec4 SH[9];
	glm::mat4 LightViewProjection;
	glm::vec4 ShadowParams;	 // x: active, y: depth bias, z: normal offset in texels, w: tan(source angle)
	glm::vec4 ShadowParams2; // x: 1 / map size, y: light depth range in world units
};

// Must match the FObject push constant block.
struct FObjectConstants
{
	glm::mat4 Model;
	glm::vec4 BaseColor;
	glm::vec4 UVTransform; // xy: UV scale
	glm::vec4 Material;	   // x: metallic, y: roughness
};

static_assert(sizeof(FViewConstants) == 448, "FViewConstants must match the std140 layout in the shaders");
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
	bool bCastShadows;
	bool bReceiveShadows;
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
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(2));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(2));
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

	EnvironmentSampler = NvDevice->createSampler(nvrhi::SamplerDesc()
													 .setAllFilters(true)
													 .setAddressU(nvrhi::SamplerAddressMode::Wrap)
													 .setAddressV(nvrhi::SamplerAddressMode::Clamp)
													 .setAddressW(nvrhi::SamplerAddressMode::Clamp));
	SkyPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Sky_frag_spv, sizeof(Sky_frag_spv));

	// Nearest sampling of the depth values: the shader does its own comparison and filtering.
	ShadowSampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
	ShadowVertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Shadow_vert_spv, sizeof(Shadow_vert_spv));
	const nvrhi::VertexAttributeDesc ShadowAttributes[] = {
		nvrhi::VertexAttributeDesc()
			.setName("POSITION")
			.setFormat(nvrhi::Format::RGB32_FLOAT)
			.setOffset(offsetof(FVertex, Position))
			.setElementStride(sizeof(FVertex)),
	};
	ShadowInputLayout = NvDevice->createInputLayout(ShadowAttributes, 1, ShadowVertexShader);
	nvrhi::BindingLayoutDesc ShadowLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex);
	ShadowLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(glm::mat4)));
	ShadowBindingLayout = NvDevice->createBindingLayout(ShadowLayoutDesc);
	nvrhi::BindingSetDesc ShadowSetDesc;
	ShadowSetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(glm::mat4)));
	ShadowBindingSet = NvDevice->createBindingSet(ShadowSetDesc, ShadowBindingLayout);

	CommandList = NvDevice->createCommandList();
	if (!ShadowSampler || !ShadowVertexShader || !ShadowInputLayout || !ShadowBindingLayout || !ShadowBindingSet ||
		!CreateShadowResources(ShadowMapSize) || !EnvironmentSampler || !SkyPixelShader || !InputLayout ||
		!BindingLayout || !ViewConstants || !Sampler || !CommandList)
	{
		return false;
	}

	// With no environment, shaders still need something bound at the environment slot.
	DummyEnvironment = UploadEnvironmentTexture({FHdrImage::CreateSolid(1, 1, glm::vec3(0.0f))}, "Dummy Environment");
	BoundEnvironment = DummyEnvironment;
	WhiteTexture = UploadTexture(FImageData::CreateSolid(1, 1, FColor8{255, 255, 255, 255}), false, false, "White");
	return DummyEnvironment && WhiteTexture.Texture && WhiteTexture.BindingSet;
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

	Result.BindingSet = CreateMeshBindingSet(Result.Texture, BoundEnvironment);
	return Result;
}

nvrhi::BindingSetHandle FRenderer::CreateMeshBindingSet(nvrhi::ITexture* Albedo, nvrhi::ITexture* Environment)
{
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, ViewConstants));
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(1, sizeof(FObjectConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Albedo));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Environment));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(1, EnvironmentSampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, ShadowMap));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(2, ShadowSampler));
	return Device.GetDevice()->createBindingSet(SetDesc, BindingLayout);
}

bool FRenderer::CreateShadowResources(uint32 Size)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	// A disabled shadow map is a 1x1 placeholder because the shaders always need something bound.
	const uint32 Actual = std::max(Size, 1u);
	nvrhi::TextureDesc Desc;
	Desc.width = Actual;
	Desc.height = Actual;
	Desc.format = DepthFormat;
	Desc.debugName = "Shadow Map";
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(1.0f));
	Desc.useClearValue = true;
	ShadowMap = NvDevice->createTexture(Desc);
	if (!ShadowMap)
	{
		return false;
	}
	ShadowFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(ShadowMap));
	if (ShadowFramebuffer && !ShadowPipeline)
	{
		nvrhi::GraphicsPipelineDesc PipelineDesc;
		PipelineDesc.inputLayout = ShadowInputLayout;
		PipelineDesc.VS = ShadowVertexShader;
		PipelineDesc.primType = nvrhi::PrimitiveType::TriangleList;
		PipelineDesc.bindingLayouts = {ShadowBindingLayout};
		// Single sided planes must be able to cast shadows too, so nothing is culled.
		PipelineDesc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
		PipelineDesc.renderState.rasterState.frontCounterClockwise = true;
		PipelineDesc.renderState.depthStencilState.depthTestEnable = true;
		PipelineDesc.renderState.depthStencilState.depthWriteEnable = true;
		PipelineDesc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::Less;
		ShadowPipeline = NvDevice->createGraphicsPipeline(PipelineDesc, ShadowFramebuffer->getFramebufferInfo());
	}
	return ShadowFramebuffer && ShadowPipeline;
}

bool FRenderer::SetShadowMapSize(uint32 Size)
{
	if (Size > 16384)
	{
		PP_LOG(Renderer, Error, "Shadow map size %u is too large", Size);
		return false;
	}
	Device.GetDevice()->waitForIdle();
	if (!CreateShadowResources(Size))
	{
		PP_LOG(Renderer, Error, "Failed to create the %u shadow map", Size);
		return false;
	}
	ShadowMapSize = Size;
	RebuildBindingSets(BoundEnvironment);
	return true;
}

void FRenderer::RebuildBindingSets(nvrhi::ITexture* Environment)
{
	BoundEnvironment = Environment;
	WhiteTexture.BindingSet = CreateMeshBindingSet(WhiteTexture.Texture, Environment);
	for (FGpuTexture& Texture : Textures)
	{
		Texture.BindingSet = CreateMeshBindingSet(Texture.Texture, Environment);
	}
}

nvrhi::TextureHandle FRenderer::UploadEnvironmentTexture(const std::vector<FHdrImage>& Chain, const char* DebugName)
{
	if (Chain.empty() || !Chain[0].IsValid())
	{
		return nullptr;
	}
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	nvrhi::TextureDesc Desc;
	Desc.width = Chain[0].Width;
	Desc.height = Chain[0].Height;
	Desc.mipLevels = static_cast<uint32>(Chain.size());
	Desc.format = nvrhi::Format::RGBA16_FLOAT;
	Desc.debugName = DebugName;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	nvrhi::TextureHandle Texture = NvDevice->createTexture(Desc);
	if (!Texture)
	{
		return nullptr;
	}

	CommandList->open();
	for (uint32 Level = 0; Level < Chain.size(); ++Level)
	{
		const FHdrImage& Image = Chain[Level];
		std::vector<uint16> Halves;
		Halves.reserve(Image.Pixels.size() * 4);
		for (const glm::vec3& Pixel : Image.Pixels)
		{
			// Half floats top out at 65504; clamp so very bright suns do not become infinities.
			const glm::vec3 Clamped = glm::clamp(Pixel, glm::vec3(0.0f), glm::vec3(65000.0f));
			Halves.push_back(glm::packHalf1x16(Clamped.r));
			Halves.push_back(glm::packHalf1x16(Clamped.g));
			Halves.push_back(glm::packHalf1x16(Clamped.b));
			Halves.push_back(glm::packHalf1x16(1.0f));
		}
		CommandList->writeTexture(Texture, 0, Level, Halves.data(), static_cast<size_t>(Image.Width) * 8);
	}
	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return Texture;
}

FEnvironmentId FRenderer::CreateEnvironment(const FHdrImage& Image, uint32 MaxWidth)
{
	if (!Image.IsValid())
	{
		PP_LOG(Renderer, Error, "CreateEnvironment called with an invalid image");
		return InvalidEnvironmentId;
	}

	FHdrImage Reduced = Image;
	while (Reduced.Width > std::max(MaxWidth, 2u) && Reduced.Width > 1)
	{
		Reduced = Reduced.Downsampled();
	}
	FHdrImage ForSH = Reduced;
	while (ForSH.Width > 128)
	{
		ForSH = ForSH.Downsampled();
	}

	constexpr uint32 MaxLevels = 8;
	const std::vector<FHdrImage> Chain = BuildPrefilteredEnvironmentChain(Reduced, MaxLevels);
	FGpuEnvironment Environment;
	Environment.Texture = UploadEnvironmentTexture(Chain, "Environment");
	if (!Environment.Texture)
	{
		return InvalidEnvironmentId;
	}
	Environment.SH = PackSH9ForShader(ProjectToSH9(ForSH));
	Environment.HighestMip = static_cast<float>(Chain.size() - 1);
	Environments.push_back(std::move(Environment));
	return static_cast<FEnvironmentId>(Environments.size() - 1);
}

bool FRenderer::IsValidEnvironment(FEnvironmentId Id) const
{
	return Id < Environments.size();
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
	Mesh.Bounds = Data.ComputeBounds();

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

nvrhi::IGraphicsPipeline* FRenderer::GetSkyPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const uint32 Key = static_cast<uint32>(Info.colorFormats[0]);
	const auto Found = SkyPipelines.find(Key);
	if (Found != SkyPipelines.end())
	{
		return Found->second;
	}

	nvrhi::GraphicsPipelineDesc Desc;
	Desc.VS = FullscreenVertexShader;
	Desc.PS = SkyPixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {BindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	Desc.renderState.depthStencilState.depthTestEnable = false;
	Desc.renderState.depthStencilState.depthWriteEnable = false;

	nvrhi::GraphicsPipelineHandle Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the sky pipeline");
		return nullptr;
	}
	return SkyPipelines.emplace(Key, std::move(Pipeline)).first->second;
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
	ViewData.InverseViewProjection = glm::inverse(ViewData.ViewProjection);
	const FGpuEnvironment* ActiveEnvironment = nullptr;
	FEnvironmentComponent ActiveEnvironmentSettings;
	Registry.ForEach<FEnvironmentComponent>(
		[&](FEntity, const FEnvironmentComponent& Component)
		{
			if (ActiveEnvironment == nullptr && IsValidEnvironment(Component.EnvironmentId))
			{
				ActiveEnvironment = &Environments[Component.EnvironmentId];
				ActiveEnvironmentSettings = Component;
			}
		});
	if (ActiveEnvironment != nullptr)
	{
		ViewData.EnvironmentParams =
			glm::vec4(ActiveEnvironmentSettings.Intensity, ActiveEnvironment->HighestMip, 1.0f, 0.0f);
		for (int Index = 0; Index < 9; ++Index)
		{
			ViewData.SH[Index] = glm::vec4(ActiveEnvironment->SH.Coefficients[Index], 0.0f);
		}
	}
	nvrhi::ITexture* const DesiredEnvironment =
		ActiveEnvironment ? ActiveEnvironment->Texture.Get() : DummyEnvironment.Get();
	if (DesiredEnvironment != BoundEnvironment)
	{
		RebuildBindingSets(DesiredEnvironment);
	}
	nvrhi::IGraphicsPipeline* SkyPipeline = nullptr;
	if (ActiveEnvironment != nullptr && ActiveEnvironmentSettings.bDrawBackground)
	{
		SkyPipeline = GetSkyPipeline(Framebuffer);
		if (SkyPipeline == nullptr)
		{
			return false;
		}
	}
	ViewData.AmbientColor = glm::vec4(AmbientColor, 1.0f);
	ViewData.LightDirection = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
	ViewData.LightColor = glm::vec4(0.0f);
	bool bFoundLight = false;
	FDirectionalLightComponent LightSettings;
	glm::vec3 LightTravel(0.0f, -1.0f, 0.0f);
	Registry.ForEach<FDirectionalLightComponent>(
		[&](FEntity Entity, const FDirectionalLightComponent& Light)
		{
			if (!bFoundLight)
			{
				bFoundLight = true;
				const glm::vec3 Forward = glm::normalize(glm::mat3(Scene.GetWorldMatrix(Entity)) * glm::vec3(0, 0, -1));
				LightSettings = Light;
				LightTravel = Forward;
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
								 MeshRenderer.Roughness,
								 MeshRenderer.bCastShadows,
								 MeshRenderer.bReceiveShadows});
			}
		});

	// ---- Shadow setup: fit an orthographic light frustum around the bounding sphere of everything drawn ----
	glm::mat4 LightViewProjection(1.0f);
	bool bRenderShadows = false;
	if (bFoundLight && LightSettings.bCastShadows && ShadowMapSize > 0 && ShadowPipeline)
	{
		glm::vec3 BoundsMin(std::numeric_limits<float>::max());
		glm::vec3 BoundsMax(std::numeric_limits<float>::lowest());
		bool bAnyCaster = false;
		for (const FDrawItem& Draw : Draws)
		{
			const FBounds& Local = Meshes[Draw.MeshId].Bounds;
			const glm::mat4 Model = Scene.GetWorldMatrix(Draw.Entity);
			for (int Corner = 0; Corner < 8; ++Corner)
			{
				const glm::vec3 Point((Corner & 1) ? Local.Max.x : Local.Min.x,
									  (Corner & 2) ? Local.Max.y : Local.Min.y,
									  (Corner & 4) ? Local.Max.z : Local.Min.z);
				const glm::vec3 World = glm::vec3(Model * glm::vec4(Point, 1.0f));
				BoundsMin = glm::min(BoundsMin, World);
				BoundsMax = glm::max(BoundsMax, World);
			}
			bAnyCaster = bAnyCaster || Draw.bCastShadows;
		}
		if (bAnyCaster)
		{
			const glm::vec3 Center = (BoundsMin + BoundsMax) * 0.5f;
			const float Radius = std::max(glm::length(BoundsMax - BoundsMin) * 0.5f, 0.5f);
			const glm::vec3 Up =
				std::abs(LightTravel.y) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			const glm::mat4 LightView = glm::lookAtRH(Center - LightTravel * Radius, Center, Up);
			const glm::mat4 LightProjection = glm::orthoRH_ZO(-Radius, Radius, -Radius, Radius, 0.0f, 2.0f * Radius);
			LightViewProjection = LightProjection * LightView;
			bRenderShadows = true;

			const float AngleRadians = glm::radians(std::clamp(LightSettings.SourceAngleDegrees, 0.0f, 45.0f));
			ViewData.LightViewProjection = LightViewProjection;
			ViewData.ShadowParams =
				glm::vec4(1.0f, LightSettings.ShadowBias / (2.0f * Radius), 1.5f, std::tan(AngleRadians));
			ViewData.ShadowParams2 = glm::vec4(1.0f / static_cast<float>(ShadowMapSize), 2.0f * Radius, 0.0f, 0.0f);
		}
	}

	// ---- Record ----
	CommandList->open();
	CommandList->writeBuffer(ViewConstants, &ViewData, sizeof(ViewData));
	CommandList->clearTextureFloat(
		HdrTexture,
		nvrhi::AllSubresources,
		nvrhi::Color(Camera.ClearColor.r, Camera.ClearColor.g, Camera.ClearColor.b, Camera.ClearColor.a));
	CommandList->clearDepthStencilTexture(DepthTexture, nvrhi::AllSubresources, true, 1.0f, false, 0);

	if (bRenderShadows)
	{
		CommandList->clearDepthStencilTexture(ShadowMap, nvrhi::AllSubresources, true, 1.0f, false, 0);
		nvrhi::GraphicsState ShadowState;
		ShadowState.pipeline = ShadowPipeline;
		ShadowState.framebuffer = ShadowFramebuffer;
		ShadowState.bindings = {ShadowBindingSet};
		ShadowState.viewport.addViewportAndScissorRect(
			nvrhi::Viewport(static_cast<float>(ShadowMapSize), static_cast<float>(ShadowMapSize)));
		for (const FDrawItem& Draw : Draws)
		{
			if (!Draw.bCastShadows)
			{
				continue;
			}
			const FGpuMesh& Mesh = Meshes[Draw.MeshId];
			ShadowState.vertexBuffers = {
				nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
			ShadowState.indexBuffer =
				nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
			CommandList->setGraphicsState(ShadowState);
			const glm::mat4 LightMvp = LightViewProjection * Scene.GetWorldMatrix(Draw.Entity);
			CommandList->setPushConstants(&LightMvp, sizeof(LightMvp));
			nvrhi::DrawArguments ShadowArgs;
			ShadowArgs.vertexCount = Mesh.IndexCount;
			CommandList->drawIndexed(ShadowArgs);
		}
	}

	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));

	if (SkyPipeline != nullptr)
	{
		nvrhi::GraphicsState SkyState = State;
		SkyState.pipeline = SkyPipeline;
		SkyState.bindings = {WhiteTexture.BindingSet};
		CommandList->setGraphicsState(SkyState);
		// The shared binding layout declares push constants, which NVRHI insists are set even though the sky ignores
		// them.
		const FObjectConstants UnusedObject{};
		CommandList->setPushConstants(&UnusedObject, sizeof(UnusedObject));
		nvrhi::DrawArguments SkyArgs;
		SkyArgs.vertexCount = 3;
		CommandList->draw(SkyArgs);
		State.pipeline = Pipeline;
	}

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
		Object.Material = glm::vec4(Draw.Metallic, Draw.Roughness, Draw.bReceiveShadows ? 1.0f : 0.0f, 0.0f);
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
