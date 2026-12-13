#include "Graphics/Renderer.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"

#include "Mesh_frag.spv.h"
#include "Mesh_vert.spv.h"
#include "OutlineMask_frag.spv.h"
#include "Outline_frag.spv.h"
#include "Pick_frag.spv.h"
#include "Pick_vert.spv.h"
#include "Shadow_vert.spv.h"
#include "SSAOBlur_frag.spv.h"
#include "SSAO_frag.spv.h"
#include "Sky_frag.spv.h"
#include "Fullscreen_vert.spv.h"
#include "Tonemap_frag.spv.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <nvrhi/utils.h>

#include <algorithm>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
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
	glm::vec4 ScreenParams;	 // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound
};

// Must match the FObject push constant block.
struct FObjectConstants
{
	glm::mat4 Model;
	glm::vec4 BaseColor;
	glm::vec2 UVScale;
	uint32 MapChannels; // see PackMapChannels
	uint32 Unused;
	glm::vec4 Material; // x: metallic, y: roughness, z: 1 when receiving shadows, w: normal scale (0: no normal map)
	glm::vec4 Emissive; // rgb: emitted light (colour * intensity)
};

static_assert(sizeof(FViewConstants) == 464, "FViewConstants must match the std140 layout in the shaders");
static_assert(sizeof(FObjectConstants) == 128, "FObjectConstants must match the push constant block");
static_assert(sizeof(FObjectConstants) <= 128, "Push constants beyond 128 bytes are not guaranteed to exist");

constexpr nvrhi::Format DepthFormat = nvrhi::Format::D32;
constexpr nvrhi::Format HdrFormat = nvrhi::Format::RGBA16_FLOAT;
constexpr nvrhi::Format OcclusionFormat = nvrhi::Format::R8_UNORM;

// Must match the FSSAO push constant block in SSAO.frag.
struct FSSAOConstants
{
	glm::mat4 InverseProjection;
	glm::vec4 Params0; // x: radius, y: falloff multiplier, z: falloff offset, w: power
	glm::vec4 Params1; // x: 1 / width, y: 1 / height, z: 0.5 * proj[0][0], w: 0.5 * proj[1][1]
	glm::vec4 Params2; // x: intensity
};
static_assert(sizeof(FSSAOConstants) == 112, "FSSAOConstants must match the push constant block");

// Must match the FBlur push constant block in SSAOBlur.frag.
struct FBlurConstants
{
	glm::vec4 Params; // xy: texel step along the blur axis, z: near plane, w: far plane
};

// Must match the FTonemap push constant block in Tonemap.frag.
struct FTonemapConstants
{
	float Exposure;
	uint32 Mode;
	uint32 bEncodeSRGB;
	uint32 Padding;
};

// Must match the FPick push constant block in Pick.vert / Pick.frag.
struct FPickConstants
{
	glm::mat4 ModelViewProjection;
	uint32 Id;
};
static_assert(sizeof(FPickConstants) == 68, "FPickConstants must match the push constant block");

constexpr nvrhi::Format PickFormat = nvrhi::Format::R32_UINT;

// Must match the FOutline push constant block in Outline.frag.
struct FOutlineConstants
{
	glm::vec4 Color;
	int32 Radius;
	uint32 bLinearize;
	uint32 Padding[2];
};
static_assert(sizeof(FOutlineConstants) == 32, "FOutlineConstants must match the push constant block");

constexpr nvrhi::Format OutlineMaskFormat = nvrhi::Format::R8_UNORM;

/** Grows Min/Max to hold the eight corners of Local moved by Model. */
void AddTransformedBounds(const FBounds& Local, const glm::mat4& Model, glm::vec3& Min, glm::vec3& Max)
{
	for (int Corner = 0; Corner < 8; ++Corner)
	{
		const glm::vec3 Point((Corner & 1) ? Local.Max.x : Local.Min.x,
							  (Corner & 2) ? Local.Max.y : Local.Min.y,
							  (Corner & 4) ? Local.Max.z : Local.Min.z);
		const glm::vec3 World = glm::vec3(Model * glm::vec4(Point, 1.0f));
		Min = glm::min(Min, World);
		Max = glm::max(Max, World);
	}
}

bool IsSRGBFormat(nvrhi::Format Format)
{
	return Format == nvrhi::Format::SRGBA8_UNORM || Format == nvrhi::Format::SBGRA8_UNORM;
}

/** True when a world matrix turns triangles inside out (an odd number of negative scales). */
bool IsMirrored(const glm::mat4& World)
{
	return glm::determinant(glm::mat3(World)) < 0.0f;
}

/** Material texture slots: binding set 1 of the mesh colour pass (GLSL bindings 16 + slot, sampler 32). */
enum EMaterialSlot : uint32
{
	BaseColorSlot,
	NormalSlot,
	MetallicSlot,
	RoughnessSlot,
	OcclusionSlot,
	EmissiveSlot,
};

/** The channels a material's maps are read from, 2 bits each from the lowest: metallic, roughness, occlusion. */
uint32 PackMapChannels(const FMeshRendererComponent& Material)
{
	return (static_cast<uint32>(Material.MetallicChannel) & 3u) |
		   (static_cast<uint32>(Material.RoughnessChannel) & 3u) << 2 |
		   (static_cast<uint32>(Material.OcclusionChannel) & 3u) << 4;
}

struct FDrawItem
{
	FEntity Entity;
	FMeshId MeshId;
	const FMeshRendererComponent* MeshRenderer;
	/** The colour pass's binding set 1. */
	nvrhi::IBindingSet* MaterialSet = nullptr;
	bool bHasNormalMap = false;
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
		nvrhi::VertexAttributeDesc()
			.setName("TANGENT")
			.setFormat(nvrhi::Format::RGBA32_FLOAT)
			.setOffset(offsetof(FVertex, Tangent))
			.setElementStride(sizeof(FVertex)),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, static_cast<uint32>(std::size(Attributes)), VertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(1, sizeof(FObjectConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(2));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(2));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(3));
	// Each layout is its own register space and descriptor set, so their slots can repeat.
	LayoutDesc.setRegisterSpaceAndDescriptorSet(0);
	ViewBindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	nvrhi::BindingLayoutDesc MaterialLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	MaterialLayoutDesc.setRegisterSpaceAndDescriptorSet(1);
	for (uint32 Slot = 0; Slot < NumMaterialTextures; ++Slot)
	{
		MaterialLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(Slot));
	}
	MaterialLayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	MaterialBindingLayout = NvDevice->createBindingLayout(MaterialLayoutDesc);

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

	SSAOPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, SSAO_frag_spv, sizeof(SSAO_frag_spv));
	SSAOBlurPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, SSAOBlur_frag_spv, sizeof(SSAOBlur_frag_spv));
	nvrhi::BindingLayoutDesc SSAOLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	SSAOLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FSSAOConstants)));
	SSAOLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	SSAOLayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	SSAOBindingLayout = NvDevice->createBindingLayout(SSAOLayoutDesc);
	nvrhi::BindingLayoutDesc BlurLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	BlurLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FBlurConstants)));
	BlurLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	BlurLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	BlurLayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	SSAOBlurBindingLayout = NvDevice->createBindingLayout(BlurLayoutDesc);

	CommandList = NvDevice->createCommandList();
	if (!SSAOPixelShader || !SSAOBlurPixelShader || !SSAOBindingLayout || !SSAOBlurBindingLayout ||
		!CreateAmbientOcclusionTextures(1, 1) || !ShadowSampler || !ShadowVertexShader || !ShadowInputLayout ||
		!ShadowBindingLayout || !ShadowBindingSet || !CreateShadowResources(ShadowMapSize) || !EnvironmentSampler ||
		!SkyPixelShader || !InputLayout || !ViewBindingLayout || !MaterialBindingLayout || !ViewConstants || !Sampler ||
		!CommandList)
	{
		return false;
	}

	// With no environment, shaders still need something bound at the environment slot.
	DummyEnvironment = UploadEnvironmentTexture({FHdrImage::CreateSolid(1, 1, glm::vec3(0.0f))}, "Dummy Environment");
	BoundEnvironment = DummyEnvironment;
	WhiteTexture = UploadTexture(FImageData::CreateSolid(1, 1, FColor8{255, 255, 255, 255}), false, false, "White");
	FlatNormalTexture =
		UploadTexture(FImageData::CreateSolid(1, 1, FColor8{128, 128, 255, 255}), false, false, "Flat Normal");
	RebuildBindingSets(BoundEnvironment);
	return DummyEnvironment && WhiteTexture && FlatNormalTexture && ViewBindingSet;
}

nvrhi::TextureHandle
FRenderer::UploadTexture(const FImageData& Image, bool bGenerateMips, bool bSRGB, const char* DebugName)
{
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
	Desc.isTypeless = true;
	Desc.debugName = DebugName;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	nvrhi::TextureHandle Texture = NvDevice->createTexture(Desc);
	if (!Texture)
	{
		return nullptr;
	}

	CommandList->open();
	CommandList->writeTexture(Texture, 0, 0, Image.Pixels.data(), static_cast<size_t>(Image.Width) * 4);
	for (uint32 Level = 0; Level < Mips.size(); ++Level)
	{
		CommandList->writeTexture(
			Texture, 0, Level + 1, Mips[Level].Pixels.data(), static_cast<size_t>(Mips[Level].Width) * 4);
	}
	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return Texture;
}

nvrhi::IBindingSet* FRenderer::GetMaterialBindingSet(const FMaterialTextures& Ids)
{
	const auto Found = MaterialBindingSets.find(Ids);
	if (Found != MaterialBindingSets.end())
	{
		return Found->second;
	}
	nvrhi::BindingSetDesc SetDesc;
	for (uint32 Slot = 0; Slot < NumMaterialTextures; ++Slot)
	{
		const FTextureId Id = Ids[Slot];
		nvrhi::ITexture* Texture = IsValidTexture(Id)
									   ? Textures[Id].Get()
									   : (Slot == NormalSlot ? FlatNormalTexture.Get() : WhiteTexture.Get());
		const bool bColor = Slot == BaseColorSlot || Slot == EmissiveSlot;
		SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(
			Slot, Texture, bColor ? nvrhi::Format::UNKNOWN : nvrhi::Format::RGBA8_UNORM));
	}
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
	nvrhi::BindingSetHandle Set = Device.GetDevice()->createBindingSet(SetDesc, MaterialBindingLayout);
	if (!Set)
	{
		PP_LOG(Renderer, Error, "Failed to create a material binding set");
		return nullptr;
	}
	return MaterialBindingSets.emplace(Ids, std::move(Set)).first->second;
}

bool FRenderer::CreateAmbientOcclusionTextures(uint32 Width, uint32 Height)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = OcclusionFormat;
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(1.0f));
	Desc.useClearValue = true;
	Desc.debugName = "Ambient Occlusion";
	OcclusionTexture = NvDevice->createTexture(Desc);
	Desc.debugName = "Ambient Occlusion Blur Temp";
	OcclusionTempTexture = NvDevice->createTexture(Desc);
	if (!OcclusionTexture || !OcclusionTempTexture)
	{
		return false;
	}
	OcclusionFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(OcclusionTexture));
	OcclusionTempFramebuffer =
		NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(OcclusionTempTexture));
	OcclusionDepthSource = nullptr; // force the depth dependent binding sets to be rebuilt
	return OcclusionFramebuffer && OcclusionTempFramebuffer;
}

void FRenderer::RebuildAmbientOcclusionBindings()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	OcclusionDepthSource = DepthTexture;

	nvrhi::BindingSetDesc SSAOSet;
	SSAOSet.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FSSAOConstants)));
	SSAOSet.addItem(nvrhi::BindingSetItem::Texture_SRV(0, DepthTexture));
	SSAOSet.addItem(nvrhi::BindingSetItem::Sampler(0, ShadowSampler));
	SSAOBindingSet = NvDevice->createBindingSet(SSAOSet, SSAOBindingLayout);

	const auto MakeBlurSet = [&](nvrhi::ITexture* Source)
	{
		nvrhi::BindingSetDesc Set;
		Set.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FBlurConstants)));
		Set.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Source));
		Set.addItem(nvrhi::BindingSetItem::Texture_SRV(1, DepthTexture));
		Set.addItem(nvrhi::BindingSetItem::Sampler(0, ShadowSampler));
		return NvDevice->createBindingSet(Set, SSAOBlurBindingLayout);
	};
	BlurHorizontalBindingSet = MakeBlurSet(OcclusionTexture);
	BlurVerticalBindingSet = MakeBlurSet(OcclusionTempTexture);
}

nvrhi::IGraphicsPipeline* FRenderer::GetPostPipeline(nvrhi::GraphicsPipelineHandle& Cache,
													 nvrhi::IShader* InPixelShader,
													 nvrhi::IBindingLayout* Layout,
													 nvrhi::IFramebuffer* Framebuffer,
													 const char* DebugName)
{
	if (Cache)
	{
		return Cache;
	}
	nvrhi::GraphicsPipelineDesc Desc;
	Desc.VS = FullscreenVertexShader;
	Desc.PS = InPixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {Layout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	Desc.renderState.depthStencilState.depthTestEnable = false;
	Desc.renderState.depthStencilState.depthWriteEnable = false;
	Cache = Device.GetDevice()->createGraphicsPipeline(Desc, Framebuffer->getFramebufferInfo());
	if (!Cache)
	{
		PP_LOG(Renderer, Error, "Failed to create the %s pipeline", DebugName);
	}
	return Cache;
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
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, ViewConstants));
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(1, sizeof(FObjectConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Environment));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(1, EnvironmentSampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, ShadowMap));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(2, ShadowSampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(3, OcclusionTexture));
	ViewBindingSet = Device.GetDevice()->createBindingSet(SetDesc, ViewBindingLayout);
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
	nvrhi::TextureHandle Texture = UploadTexture(Image, bGenerateMips, bSRGB, "Texture");
	if (!Texture)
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
	Desc.bindingLayouts = {ViewBindingLayout};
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

nvrhi::IGraphicsPipeline* FRenderer::GetPipeline(nvrhi::IFramebuffer* Framebuffer, bool bMirrored)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const uint32 Key = static_cast<uint32>(Info.colorFormats[0]) | (bMirrored ? 0x80000000u : 0u);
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
	Desc.bindingLayouts = {ViewBindingLayout, MaterialBindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::Back;
	Desc.renderState.rasterState.frontCounterClockwise = !bMirrored;
	Desc.renderState.depthStencilState.depthTestEnable = true;
	Desc.renderState.depthStencilState.depthWriteEnable = true;
	// LessEqual so the colour pass accepts the depths the depth pre-pass already wrote (the same vertex shader runs
	// in both, so the values are bit identical).
	Desc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::LessOrEqual;

	nvrhi::GraphicsPipelineHandle Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the mesh pipeline");
		return nullptr;
	}
	return Pipelines.emplace(Key, std::move(Pipeline)).first->second;
}

bool FRenderer::Render(const FScene& Scene, nvrhi::ITexture* ColorTarget, const FRenderView* ViewOverride)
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

	// The view: the caller's, or the scene's first camera.
	bool bHasCamera = false;
	FCameraComponent Camera;
	glm::mat4 CameraToWorld(1.0f);
	if (ViewOverride != nullptr)
	{
		bHasCamera = true;
		Camera = ViewOverride->Camera;
		CameraToWorld = ViewOverride->CameraToWorld;
	}
	else
	{
		Registry.ForEach<FCameraComponent>(
			[&](FEntity Entity, const FCameraComponent& Component)
			{
				if (!bHasCamera)
				{
					bHasCamera = true;
					Camera = Component;
					CameraToWorld = Scene.GetWorldMatrix(Entity);
				}
			});
	}

	nvrhi::IDevice* NvDevice = Device.GetDevice();

	if (!bHasCamera)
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
	nvrhi::IGraphicsPipeline* const ColorPipelines[2] = {GetPipeline(Framebuffer, false),
														 GetPipeline(Framebuffer, true)};
	if (ColorPipelines[0] == nullptr || ColorPipelines[1] == nullptr)
	{
		return false;
	}

	// ---- Ambient occlusion resources (sized to the target) ----
	nvrhi::FramebufferHandle DepthOnlyFramebuffer;
	nvrhi::IGraphicsPipeline* PrepassGraphicsPipelines[2] = {nullptr, nullptr};
	nvrhi::IGraphicsPipeline* SSAOGraphicsPipeline = nullptr;
	nvrhi::IGraphicsPipeline* BlurGraphicsPipeline = nullptr;
	if (AmbientOcclusion.bEnabled)
	{
		if (OcclusionTexture->getDesc().width != TargetDesc.width ||
			OcclusionTexture->getDesc().height != TargetDesc.height)
		{
			NvDevice->waitForIdle();
			if (!CreateAmbientOcclusionTextures(TargetDesc.width, TargetDesc.height))
			{
				return false;
			}
			RebuildBindingSets(BoundEnvironment);
		}
		if (OcclusionDepthSource != DepthTexture.Get())
		{
			RebuildAmbientOcclusionBindings();
		}
		DepthOnlyFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(DepthTexture));
		for (int32 Mirrored = 0; Mirrored < 2; ++Mirrored)
		{
			if (!PrepassPipelines[Mirrored])
			{
				nvrhi::GraphicsPipelineDesc PrepassDesc;
				PrepassDesc.inputLayout = InputLayout;
				PrepassDesc.VS = VertexShader; // the same shader as the colour pass keeps depths bit identical
				PrepassDesc.primType = nvrhi::PrimitiveType::TriangleList;
				PrepassDesc.bindingLayouts = {ViewBindingLayout};
				PrepassDesc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::Back;
				PrepassDesc.renderState.rasterState.frontCounterClockwise = Mirrored == 0;
				PrepassDesc.renderState.depthStencilState.depthTestEnable = true;
				PrepassDesc.renderState.depthStencilState.depthWriteEnable = true;
				PrepassDesc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::Less;
				PrepassPipelines[Mirrored] =
					NvDevice->createGraphicsPipeline(PrepassDesc, DepthOnlyFramebuffer->getFramebufferInfo());
			}
			PrepassGraphicsPipelines[Mirrored] = PrepassPipelines[Mirrored];
		}
		SSAOGraphicsPipeline =
			GetPostPipeline(SSAOPipeline, SSAOPixelShader, SSAOBindingLayout, OcclusionFramebuffer, "SSAO");
		BlurGraphicsPipeline = GetPostPipeline(
			SSAOBlurPipeline, SSAOBlurPixelShader, SSAOBlurBindingLayout, OcclusionFramebuffer, "SSAO blur");
		if (!PrepassGraphicsPipelines[0] || !PrepassGraphicsPipelines[1] || !SSAOGraphicsPipeline ||
			!BlurGraphicsPipeline || !SSAOBindingSet)
		{
			return false;
		}
	}

	// ---- Per view data ----
	const float Aspect = static_cast<float>(TargetDesc.width) / static_cast<float>(TargetDesc.height);
	const glm::mat4 View = glm::inverse(CameraToWorld);

	FViewConstants ViewData{};
	ViewData.ViewProjection = Camera.GetProjectionMatrix(Aspect) * View;
	ViewData.CameraPosition = glm::vec4(glm::vec3(CameraToWorld[3]), 1.0f);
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
				Draws.push_back({Entity, MeshRenderer.MeshId, &MeshRenderer, nullptr, false});
			}
		});

	const bool bUseAmbientOcclusion = PrepassGraphicsPipelines[0] != nullptr && !Draws.empty();
	ViewData.ScreenParams = glm::vec4(1.0f / static_cast<float>(TargetDesc.width),
									  1.0f / static_cast<float>(TargetDesc.height),
									  bUseAmbientOcclusion ? 1.0f : 0.0f,
									  0.0f);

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
			AddTransformedBounds(Meshes[Draw.MeshId].Bounds, Scene.GetWorldMatrix(Draw.Entity), BoundsMin, BoundsMax);
			bAnyCaster = bAnyCaster || Draw.MeshRenderer->bCastShadows;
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

	// ---- Outline resources (only views that ask for one) ----
	const bool bDrawOutline = ViewOverride != nullptr && !ViewOverride->Outlined.empty();
	nvrhi::IGraphicsPipeline* OutlineGraphicsPipeline = nullptr;
	if (bDrawOutline)
	{
		if (!EnsureOutlineResources(TargetDesc.width, TargetDesc.height))
		{
			return false;
		}
		OutlineGraphicsPipeline = GetOutlinePipeline(TargetFramebuffer);
		if (OutlineGraphicsPipeline == nullptr)
		{
			return false;
		}
	}

	// ---- Material binding sets, made before recording so that a failure leaves nothing open ----
	for (FDrawItem& Draw : Draws)
	{
		const FMeshRendererComponent& Material = *Draw.MeshRenderer;
		FMaterialTextures Ids;
		Ids[BaseColorSlot] = Material.TextureId;
		Ids[NormalSlot] = Material.NormalTextureId;
		Ids[MetallicSlot] = Material.MetallicTextureId;
		Ids[RoughnessSlot] = Material.RoughnessTextureId;
		Ids[OcclusionSlot] = Material.OcclusionTextureId;
		Ids[EmissiveSlot] = Material.EmissiveTextureId;
		for (FTextureId& Id : Ids)
		{
			Id = IsValidTexture(Id) ? Id : InvalidTextureId;
		}
		Draw.bHasNormalMap = Ids[NormalSlot] != InvalidTextureId;
		Draw.MaterialSet = GetMaterialBindingSet(Ids);
		if (Draw.MaterialSet == nullptr)
		{
			return false;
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
			if (!Draw.MeshRenderer->bCastShadows)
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

	if (bUseAmbientOcclusion)
	{
		// Depth pre-pass: fills the depth buffer so the occlusion passes can read it before any shading happens.
		nvrhi::GraphicsState PrepassState;
		PrepassState.framebuffer = DepthOnlyFramebuffer;
		PrepassState.bindings = {ViewBindingSet};
		PrepassState.viewport.addViewportAndScissorRect(
			nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));
		for (const FDrawItem& Draw : Draws)
		{
			const FGpuMesh& Mesh = Meshes[Draw.MeshId];
			PrepassState.vertexBuffers = {
				nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
			PrepassState.indexBuffer =
				nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
			FObjectConstants PrepassObject{};
			PrepassObject.Model = Scene.GetWorldMatrix(Draw.Entity);
			PrepassState.pipeline = PrepassGraphicsPipelines[IsMirrored(PrepassObject.Model) ? 1 : 0];
			CommandList->setGraphicsState(PrepassState);
			CommandList->setPushConstants(&PrepassObject, sizeof(PrepassObject));
			nvrhi::DrawArguments PrepassArgs;
			PrepassArgs.vertexCount = Mesh.IndexCount;
			CommandList->drawIndexed(PrepassArgs);
		}

		const glm::mat4 Projection = Camera.GetProjectionMatrix(Aspect);
		const float Radius = std::max(AmbientOcclusion.Radius, 0.01f);
		const float FalloffRange = 0.615f * Radius;
		const float FalloffFrom = Radius * (1.0f - 0.615f);

		FSSAOConstants SSAOData{};
		SSAOData.InverseProjection = glm::inverse(Projection);
		SSAOData.Params0 = glm::vec4(
			Radius, -1.0f / FalloffRange, FalloffFrom / FalloffRange + 1.0f, std::max(AmbientOcclusion.Power, 0.01f));
		SSAOData.Params1 = glm::vec4(1.0f / static_cast<float>(TargetDesc.width),
									 1.0f / static_cast<float>(TargetDesc.height),
									 0.5f * Projection[0][0],
									 0.5f * Projection[1][1]);
		SSAOData.Params2 = glm::vec4(std::clamp(AmbientOcclusion.Intensity, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f);

		const nvrhi::Viewport FullViewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height));
		nvrhi::GraphicsState OcclusionState;
		OcclusionState.pipeline = SSAOGraphicsPipeline;
		OcclusionState.framebuffer = OcclusionFramebuffer;
		OcclusionState.bindings = {SSAOBindingSet};
		OcclusionState.viewport.addViewportAndScissorRect(FullViewport);
		CommandList->setGraphicsState(OcclusionState);
		CommandList->setPushConstants(&SSAOData, sizeof(SSAOData));
		nvrhi::DrawArguments FullscreenDraw;
		FullscreenDraw.vertexCount = 3;
		CommandList->draw(FullscreenDraw);

		// Separable bilateral blur: horizontal into the temp target, vertical back into the final texture.
		FBlurConstants BlurData{};
		nvrhi::GraphicsState BlurState;
		BlurState.pipeline = BlurGraphicsPipeline;
		BlurState.viewport.addViewportAndScissorRect(FullViewport);

		BlurState.framebuffer = OcclusionTempFramebuffer;
		BlurState.bindings = {BlurHorizontalBindingSet};
		BlurData.Params =
			glm::vec4(1.0f / static_cast<float>(TargetDesc.width), 0.0f, Camera.NearPlane, Camera.FarPlane);
		CommandList->setGraphicsState(BlurState);
		CommandList->setPushConstants(&BlurData, sizeof(BlurData));
		CommandList->draw(FullscreenDraw);

		BlurState.framebuffer = OcclusionFramebuffer;
		BlurState.bindings = {BlurVerticalBindingSet};
		BlurData.Params =
			glm::vec4(0.0f, 1.0f / static_cast<float>(TargetDesc.height), Camera.NearPlane, Camera.FarPlane);
		CommandList->setGraphicsState(BlurState);
		CommandList->setPushConstants(&BlurData, sizeof(BlurData));
		CommandList->draw(FullscreenDraw);
	}

	nvrhi::GraphicsState State;
	State.framebuffer = Framebuffer;
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));

	if (SkyPipeline != nullptr)
	{
		nvrhi::GraphicsState SkyState = State;
		SkyState.pipeline = SkyPipeline;
		SkyState.bindings = {ViewBindingSet};
		CommandList->setGraphicsState(SkyState);
		// The shared binding layout declares push constants, which NVRHI insists are set even though the sky ignores
		// them.
		const FObjectConstants UnusedObject{};
		CommandList->setPushConstants(&UnusedObject, sizeof(UnusedObject));
		nvrhi::DrawArguments SkyArgs;
		SkyArgs.vertexCount = 3;
		CommandList->draw(SkyArgs);
	}

	for (const FDrawItem& Draw : Draws)
	{
		const FGpuMesh& Mesh = Meshes[Draw.MeshId];
		const FMeshRendererComponent& Material = *Draw.MeshRenderer;
		State.bindings = {ViewBindingSet, Draw.MaterialSet};
		State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
		State.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
		FObjectConstants Object{};
		Object.Model = Scene.GetWorldMatrix(Draw.Entity);
		State.pipeline = ColorPipelines[IsMirrored(Object.Model) ? 1 : 0];
		CommandList->setGraphicsState(State);

		Object.BaseColor = Material.BaseColor;
		Object.UVScale = Material.UVScale;
		Object.MapChannels = PackMapChannels(Material);
		// A normal scale of 0 tells the shader to skip the normal map, so meshes without one shade exactly as before.
		const float NormalScale = Draw.bHasNormalMap ? std::max(Material.NormalScale, 0.0f) : 0.0f;
		Object.Material =
			glm::vec4(Material.Metallic, Material.Roughness, Material.bReceiveShadows ? 1.0f : 0.0f, NormalScale);
		Object.Emissive = glm::vec4(
			glm::max(Material.EmissiveColor, glm::vec3(0.0f)) * std::max(Material.EmissiveIntensity, 0.0f), 0.0f);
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

	if (bDrawOutline)
	{
		DrawOutline(Scene,
					*ViewOverride,
					ViewData.ViewProjection,
					TargetFramebuffer,
					OutlineGraphicsPipeline,
					IsSRGBFormat(TargetDesc.format));
	}

	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return true;
}

glm::mat4 MakePickMatrix(const glm::uvec2& ViewSize, const glm::uvec2& Pixel)
{
	const glm::vec2 Size(ViewSize);
	// The pixel's centre in normalised device coordinates (y up, while pixel rows count down from the top).
	const glm::vec2 Center(2.0f * (static_cast<float>(Pixel.x) + 0.5f) / Size.x - 1.0f,
						   1.0f - 2.0f * (static_cast<float>(Pixel.y) + 0.5f) / Size.y);
	// x' = Size.x * (x - Center.x) in NDC, written for clip space so it holds before the divide by w.
	glm::mat4 Matrix(1.0f);
	Matrix[0][0] = Size.x;
	Matrix[1][1] = Size.y;
	Matrix[3][0] = -Size.x * Center.x;
	Matrix[3][1] = -Size.y * Center.y;
	return Matrix;
}

bool FRenderer::EnsurePickResources()
{
	if (PickPipelines[0])
	{
		return true;
	}
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	PickVertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Pick_vert_spv, sizeof(Pick_vert_spv));
	PickPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Pick_frag_spv, sizeof(Pick_frag_spv));
	if (!PickVertexShader || !PickPixelShader)
	{
		PP_LOG(Renderer, Error, "Failed to create the picking shaders");
		return false;
	}
	const nvrhi::VertexAttributeDesc Attributes[] = {
		nvrhi::VertexAttributeDesc()
			.setName("POSITION")
			.setFormat(nvrhi::Format::RGB32_FLOAT)
			.setOffset(offsetof(FVertex, Position))
			.setElementStride(sizeof(FVertex)),
	};
	PickInputLayout = NvDevice->createInputLayout(Attributes, 1, PickVertexShader);
	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FPickConstants)));
	PickBindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FPickConstants)));
	PickBindingSet = PickBindingLayout ? NvDevice->createBindingSet(SetDesc, PickBindingLayout) : nullptr;

	nvrhi::TextureDesc TargetDesc;
	TargetDesc.width = 1;
	TargetDesc.height = 1;
	TargetDesc.format = PickFormat;
	TargetDesc.debugName = "Pick Target";
	TargetDesc.isRenderTarget = true;
	TargetDesc.initialState = nvrhi::ResourceStates::RenderTarget;
	TargetDesc.keepInitialState = true;
	TargetDesc.setClearValue(nvrhi::Color(0.0f));
	TargetDesc.useClearValue = true;
	PickTarget = NvDevice->createTexture(TargetDesc);
	nvrhi::TextureDesc DepthDesc = TargetDesc;
	DepthDesc.format = DepthFormat;
	DepthDesc.debugName = "Pick Depth";
	DepthDesc.initialState = nvrhi::ResourceStates::DepthWrite;
	DepthDesc.setClearValue(nvrhi::Color(1.0f));
	PickDepth = NvDevice->createTexture(DepthDesc);
	if (!PickInputLayout || !PickBindingSet || !PickTarget || !PickDepth)
	{
		PP_LOG(Renderer, Error, "Failed to create the picking resources");
		return false;
	}
	PickFramebuffer = NvDevice->createFramebuffer(
		nvrhi::FramebufferDesc().addColorAttachment(PickTarget).setDepthAttachment(PickDepth));

	nvrhi::GraphicsPipelineDesc PipelineDesc;
	PipelineDesc.inputLayout = PickInputLayout;
	PipelineDesc.VS = PickVertexShader;
	PipelineDesc.PS = PickPixelShader;
	PipelineDesc.primType = nvrhi::PrimitiveType::TriangleList;
	PipelineDesc.bindingLayouts = {PickBindingLayout};
	// The same culling and depth test as the colour pass: only what is visible can be picked.
	PipelineDesc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::Back;
	PipelineDesc.renderState.depthStencilState.depthTestEnable = true;
	PipelineDesc.renderState.depthStencilState.depthWriteEnable = true;
	PipelineDesc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::Less;
	for (int32 Mirrored = 0; Mirrored < 2 && PickFramebuffer; ++Mirrored)
	{
		PipelineDesc.renderState.rasterState.frontCounterClockwise = Mirrored == 0;
		PickPipelines[Mirrored] = NvDevice->createGraphicsPipeline(PipelineDesc, PickFramebuffer->getFramebufferInfo());
	}
	if (!PickPipelines[0] || !PickPipelines[1])
	{
		PickPipelines[0] = nullptr;
		PickPipelines[1] = nullptr;
		PP_LOG(Renderer, Error, "Failed to create the picking pipeline");
		return false;
	}
	return true;
}

FEntity
FRenderer::Pick(const FScene& Scene, const FRenderView& View, const glm::uvec2& ViewSize, const glm::vec2& Pixel)
{
	// Written so NaN positions fail too.
	if (ViewSize.x == 0 || ViewSize.y == 0 || !(Pixel.x >= 0.0f && Pixel.y >= 0.0f) ||
		!(Pixel.x < static_cast<float>(ViewSize.x) && Pixel.y < static_cast<float>(ViewSize.y)))
	{
		return NullEntity;
	}
	if (!EnsurePickResources())
	{
		return NullEntity;
	}

	struct FPickDraw
	{
		FEntity Entity;
		FMeshId MeshId;
	};
	std::vector<FPickDraw> Draws;
	Scene.GetRegistry().ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent& MeshRenderer)
		{
			if (IsValidMesh(MeshRenderer.MeshId))
			{
				Draws.push_back({Entity, MeshRenderer.MeshId});
			}
		});

	const float Aspect = static_cast<float>(ViewSize.x) / static_cast<float>(ViewSize.y);
	const glm::mat4 ViewProjection = MakePickMatrix(ViewSize, glm::uvec2(Pixel)) *
									 View.Camera.GetProjectionMatrix(Aspect) * glm::inverse(View.CameraToWorld);

	CommandList->open();
	CommandList->clearTextureUInt(PickTarget, nvrhi::AllSubresources, 0);
	CommandList->clearDepthStencilTexture(PickDepth, nvrhi::AllSubresources, true, 1.0f, false, 0);
	nvrhi::GraphicsState State;
	State.framebuffer = PickFramebuffer;
	State.bindings = {PickBindingSet};
	State.viewport.addViewportAndScissorRect(nvrhi::Viewport(1.0f, 1.0f));
	for (size_t Index = 0; Index < Draws.size(); ++Index)
	{
		const FGpuMesh& Mesh = Meshes[Draws[Index].MeshId];
		State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
		State.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
		const glm::mat4 World = Scene.GetWorldMatrix(Draws[Index].Entity);
		State.pipeline = PickPipelines[IsMirrored(World) ? 1 : 0];
		CommandList->setGraphicsState(State);
		FPickConstants Constants{};
		Constants.ModelViewProjection = ViewProjection * World;
		Constants.Id = static_cast<uint32>(Index) + 1;
		CommandList->setPushConstants(&Constants, sizeof(Constants));
		nvrhi::DrawArguments Args;
		Args.vertexCount = Mesh.IndexCount;
		CommandList->drawIndexed(Args);
	}
	CommandList->close();
	Device.GetDevice()->executeCommandList(CommandList);

	std::vector<uint8> Pixels;
	uint32 Id = 0;
	if (!Device.ReadbackTexture(PickTarget, Pixels) || Pixels.size() < sizeof(Id))
	{
		return NullEntity;
	}
	std::memcpy(&Id, Pixels.data(), sizeof(Id));
	return Id == 0 || Id > Draws.size() ? NullEntity : Draws[Id - 1].Entity;
}

std::optional<FBounds> FRenderer::GetWorldBounds(const FScene& Scene, std::span<const FEntity> Entities) const
{
	const FRegistry& Registry = Scene.GetRegistry();
	glm::vec3 Min(std::numeric_limits<float>::max());
	glm::vec3 Max(std::numeric_limits<float>::lowest());
	bool bAny = false;
	for (FEntity Entity : Entities)
	{
		const FMeshRendererComponent* MeshRenderer =
			Registry.IsValid(Entity) ? Registry.FindComponent<FMeshRendererComponent>(Entity) : nullptr;
		if (MeshRenderer != nullptr && IsValidMesh(MeshRenderer->MeshId))
		{
			AddTransformedBounds(Meshes[MeshRenderer->MeshId].Bounds, Scene.GetWorldMatrix(Entity), Min, Max);
			bAny = true;
		}
	}
	if (!bAny)
	{
		return std::nullopt;
	}
	return FBounds{Min, Max};
}

bool FRenderer::EnsureOutlineResources(uint32 Width, uint32 Height)
{
	if (!EnsurePickResources())
	{
		return false;
	}
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	if (!OutlinePixelShader)
	{
		OutlineMaskPixelShader =
			Device.CreateShader(nvrhi::ShaderType::Pixel, OutlineMask_frag_spv, sizeof(OutlineMask_frag_spv));
		OutlinePixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Outline_frag_spv, sizeof(Outline_frag_spv));
		nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
		LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FOutlineConstants)));
		LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
		LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
		OutlineBindingLayout = NvDevice->createBindingLayout(LayoutDesc);
		if (!OutlineMaskPixelShader || !OutlinePixelShader || !OutlineBindingLayout)
		{
			PP_LOG(Renderer, Error, "Failed to create the outline shaders");
			return false;
		}
	}
	if (OutlineMask && OutlineMask->getDesc().width == Width && OutlineMask->getDesc().height == Height)
	{
		return true;
	}

	nvrhi::TextureDesc Desc;
	Desc.width = Width;
	Desc.height = Height;
	Desc.format = OutlineMaskFormat;
	Desc.debugName = "Outline Mask";
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(0.0f));
	Desc.useClearValue = true;
	OutlineMask = NvDevice->createTexture(Desc);
	if (!OutlineMask)
	{
		return false;
	}
	OutlineMaskFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(OutlineMask));
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FOutlineConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, OutlineMask));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, ClampSampler));
	OutlineBindingSet = NvDevice->createBindingSet(SetDesc, OutlineBindingLayout);
	if (!OutlineMaskPipeline && OutlineMaskFramebuffer)
	{
		nvrhi::GraphicsPipelineDesc PipelineDesc;
		PipelineDesc.inputLayout = PickInputLayout;
		PipelineDesc.VS = PickVertexShader;
		PipelineDesc.PS = OutlineMaskPixelShader;
		PipelineDesc.primType = nvrhi::PrimitiveType::TriangleList;
		PipelineDesc.bindingLayouts = {PickBindingLayout};
		// Culled like the colour pass, but not depth tested: the outline shows the whole silhouette.
		PipelineDesc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::Back;
		PipelineDesc.renderState.rasterState.frontCounterClockwise = true;
		PipelineDesc.renderState.depthStencilState.depthTestEnable = false;
		PipelineDesc.renderState.depthStencilState.depthWriteEnable = false;
		OutlineMaskPipeline =
			NvDevice->createGraphicsPipeline(PipelineDesc, OutlineMaskFramebuffer->getFramebufferInfo());
	}
	if (!OutlineMaskFramebuffer || !OutlineBindingSet || !OutlineMaskPipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the outline resources");
		return false;
	}
	return true;
}

nvrhi::IGraphicsPipeline* FRenderer::GetOutlinePipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const uint32 Key = static_cast<uint32>(Info.colorFormats[0]);
	const auto Found = OutlinePipelines.find(Key);
	if (Found != OutlinePipelines.end())
	{
		return Found->second;
	}
	nvrhi::GraphicsPipelineDesc Desc;
	Desc.VS = FullscreenVertexShader;
	Desc.PS = OutlinePixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {OutlineBindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	Desc.renderState.depthStencilState.depthTestEnable = false;
	Desc.renderState.depthStencilState.depthWriteEnable = false;
	nvrhi::BlendState::RenderTarget& Blend = Desc.renderState.blendState.targets[0];
	Blend.blendEnable = true;
	Blend.srcBlend = nvrhi::BlendFactor::SrcAlpha;
	Blend.destBlend = nvrhi::BlendFactor::InvSrcAlpha;
	Blend.srcBlendAlpha = nvrhi::BlendFactor::One;
	Blend.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
	nvrhi::GraphicsPipelineHandle Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create the outline pipeline");
		return nullptr;
	}
	return OutlinePipelines.emplace(Key, std::move(Pipeline)).first->second;
}

void FRenderer::DrawOutline(const FScene& Scene,
							const FRenderView& View,
							const glm::mat4& ViewProjection,
							nvrhi::IFramebuffer* TargetFramebuffer,
							nvrhi::IGraphicsPipeline* Pipeline,
							bool bSRGBTarget)
{
	const nvrhi::Viewport Viewport(static_cast<float>(OutlineMask->getDesc().width),
								   static_cast<float>(OutlineMask->getDesc().height));
	CommandList->clearTextureFloat(OutlineMask, nvrhi::AllSubresources, nvrhi::Color(0.0f));
	nvrhi::GraphicsState MaskState;
	MaskState.pipeline = OutlineMaskPipeline;
	MaskState.framebuffer = OutlineMaskFramebuffer;
	MaskState.bindings = {PickBindingSet};
	MaskState.viewport.addViewportAndScissorRect(Viewport);
	const FRegistry& Registry = Scene.GetRegistry();
	for (FEntity Entity : View.Outlined)
	{
		const FMeshRendererComponent* MeshRenderer =
			Registry.IsValid(Entity) ? Registry.FindComponent<FMeshRendererComponent>(Entity) : nullptr;
		if (MeshRenderer == nullptr || !IsValidMesh(MeshRenderer->MeshId))
		{
			continue;
		}
		const FGpuMesh& Mesh = Meshes[MeshRenderer->MeshId];
		MaskState.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(Mesh.VertexBuffer).setSlot(0).setOffset(0)};
		MaskState.indexBuffer =
			nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
		CommandList->setGraphicsState(MaskState);
		FPickConstants Constants{};
		Constants.ModelViewProjection = ViewProjection * Scene.GetWorldMatrix(Entity);
		CommandList->setPushConstants(&Constants, sizeof(Constants));
		nvrhi::DrawArguments Args;
		Args.vertexCount = Mesh.IndexCount;
		CommandList->drawIndexed(Args);
	}

	nvrhi::GraphicsState OutlineState;
	OutlineState.pipeline = Pipeline;
	OutlineState.framebuffer = TargetFramebuffer;
	OutlineState.bindings = {OutlineBindingSet};
	OutlineState.viewport.addViewportAndScissorRect(Viewport);
	CommandList->setGraphicsState(OutlineState);
	FOutlineConstants Constants{};
	Constants.Color = View.OutlineColor;
	Constants.Radius = std::max(View.OutlineWidth, 0);
	Constants.bLinearize = bSRGBTarget ? 1u : 0u;
	CommandList->setPushConstants(&Constants, sizeof(Constants));
	nvrhi::DrawArguments FullscreenArgs;
	FullscreenArgs.vertexCount = 3;
	CommandList->draw(FullscreenArgs);
}
