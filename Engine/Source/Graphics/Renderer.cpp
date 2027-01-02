#include "Graphics/Renderer.h"

#include "Core/Frustum.h"
#include "Core/Log.h"
#include "Core/Material.h"
#include "Core/ParticleImages.h"
#include "Core/Particles.h"
#include "Core/WidgetLayout.h"
#include "Graphics/BindingConventions.h"
#include "Graphics/BufferCapacity.h"
#include "Graphics/ClearTexture.h"
#include "Graphics/LandscapeRenderer.h"
#include "Graphics/LocalLighting.h"
#include "Graphics/MaterialLibrary.h"
#include "Graphics/MeshSkinner.h"
#include "Graphics/OverlayRenderer.h"
#include "Graphics/ParticleRenderer.h"
#include "Graphics/WidgetRenderer.h"

#include "AlphaTest_frag.spv.h"
#include "DepthResolve_frag.spv.h"
#include "Mesh_frag.spv.h"
#include "Mesh_vert.spv.h"
#include "OutlineMask_frag.spv.h"
#include "Outline_frag.spv.h"
#include "Pick_frag.spv.h"
#include "SSAOBlur_frag.spv.h"
#include "SSAO_frag.spv.h"
#include "Silhouette_vert.spv.h"
#include "Sky_frag.spv.h"
#include "Surface_vert.spv.h"
#include "Fullscreen_vert.spv.h"
#include "TonemapResolve_frag.spv.h"
#include "Tonemap_frag.spv.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <nvrhi/utils.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <unordered_set>

/** What the shaders read of a mesh. Must match FObject in Object.glsl (std430). */
struct FObjectData
{
	glm::mat4 World;
	glm::vec4 BaseColor;
	glm::vec2 UVScale;
	uint32 Flags; // PackMapChannels and BlendedFlag
	float AlphaCutoff;
	glm::vec4 Material; // x: metallic, y: roughness, z: 1 when receiving shadows, w: normal scale (0: no normal map)
	glm::vec3 Emissive; // emitted light (colour * intensity)
	uint32 Padding;
	glm::vec4 CustomData; // for materials from the Material Editor
};

/** A mesh of the scene, for the passes of one image. */
struct FMeshDraw
{
	FEntity Entity;
	const FMeshRendererComponent* Material = nullptr;
	/** The one from the Material Editor that it has in place of what Material says of its surface, or null. */
	const FGpuMaterial* Graph = nullptr;
	/** Its graph cannot be drawn with. */
	bool bBroken = false;
	// What the passes ask of its surface, whoever says it.
	EAlphaMode AlphaMode = EAlphaMode::Opaque;
	float AlphaCutoff = 0.0f;
	bool bDoubleSided = false;
	const FGpuMesh* Mesh = nullptr;
	/** Null for a mesh that is drawn as it is in its file. */
	const FPosedMesh* Posed = nullptr;
	/** Around the mesh, in the entity's space. */
	FBounds Bounds;
	glm::mat4 World{1.0f};
	/** Times the material's base colour. */
	glm::vec4 Tint{1.0f};
	bool bMirrored = false;
	/** At least a part of it is in the image, and not hidden. */
	bool bVisible = false;
	/** It would be in the image if nothing were in front of it. */
	bool bHidden = false;
	/** Which of the mesh's levels is drawn: 0 is the mesh itself. */
	uint32 Level = 0;
	/** From the camera to the sphere around it, 0 in there, in metres. */
	float Distance = 0.0f;
	/** The radius of that sphere. */
	float Radius = 0.0f;
	/** Binding set 1 of every pass that reads the material, with the engine's own shaders. */
	nvrhi::IBindingSet* MaterialSet = nullptr;
	/** Binding sets 1 and 2 of the colour pass for a tile of a landscape, null for all other meshes. */
	nvrhi::IBindingSet* GroundSet = nullptr;
	nvrhi::IBindingSet* TileSet = nullptr;
	/** Its index in FRenderer::Objects, once a pass draws it. */
	uint32 Object = NoObject;

	static constexpr uint32 NoObject = 0xFFFFFFFFu;

	bool IsBlended() const { return AlphaMode == EAlphaMode::Blend; }
};

/** Copies of a mesh that one call draws. */
struct FMeshBatch
{
	/** The pipeline's key (GetMeshPipelineKey). */
	uint32 PipelineKey = 0;
	nvrhi::IGraphicsPipeline* Pipeline = nullptr;
	/** Null if the pass does not read the material. */
	nvrhi::IBindingSet* MaterialSet = nullptr;
	/** Of a tile of a landscape in the colour pass, null for all else. */
	nvrhi::IBindingSet* TileSet = nullptr;
	const FGpuMesh* Mesh = nullptr;
	uint32 Level = 0;
	const FPosedMesh* Posed = nullptr;
	/** Which of FRenderer::Instances are its copies. */
	uint32 FirstInstance = 0;
	uint32 NumInstances = 0;
};

namespace
{
/** What is drawn into one image of a point or spot light's shadows. */
struct FFaceBatches
{
	const FShadowFace* Face = nullptr;
	std::vector<FMeshBatch> Batches;
};

/** Blended meshes, then particle systems in front of them: what is drawn before the next that are in front of those. */
struct FBlendedRun
{
	std::vector<FMeshBatch> Meshes;
	/** Of FParticleRenderer::GetDraws. */
	uint32 FirstParticles = 0;
	uint32 NumParticles = 0;
};

/** 256 MB. */
constexpr uint32 MaxLightShadowAtlasSize = 8192;

/** Textures stay sharp along surfaces seen from the side, such as the ground. */
constexpr float MaxAnisotropy = 8.0f;

/** How many pixels a simpler version of a mesh may be off where it is drawn. */
constexpr float MaxLevelError = 1.0f;

// Finding what is hidden takes time too, so only few triangles are drawn for that, of the meshes that hide the most.
/** Meshes with more triangles than this are left out. */
constexpr uint32 MaxTrianglesOfOccluder = 1024;
constexpr uint32 MaxTrianglesOfOccluders = 8192;
/** How large a mesh has to be to hide something that matters: its radius in parts of its distance. */
constexpr float MinSizeOfOccluder = 0.05f;
/** What is in the image has to have as many meshes, or as many triangles, for it to be worthwhile. */
constexpr uint32 MinMeshesToFindHidden = 32;
constexpr uint64 MinTrianglesToFindHidden = 50000;

// Must match the FView uniform block in View.glsl (std140).
struct FViewConstants
{
	glm::mat4 ViewProjection;
	glm::vec4 LightDirection;
	glm::vec4 LightColor;
	glm::vec4 AmbientColor;
	glm::vec4 CameraPosition;
	glm::mat4 InverseViewProjection;
	glm::vec4 EnvironmentParams; // x: intensity, y: highest mip, z: 1 when one is bound, w: 1 when it is the background
	glm::vec4 SH[9];
	glm::mat4 WorldToLight;
	glm::vec4 ShadowCascades[MaxShadowCascades]; // xy: middle, z: 1 / width, w: near depth
	glm::vec4 ShadowRanges;						 // the depth range of each cascade
	glm::vec4 ShadowParams;	 // x: number of cascades, y: depth bias, z: normal offset in texels, w: tan(source angle)
	glm::vec4 ShadowParams2; // x: 1 / map size, y: where shadows fade out, z: 1 / over how many metres
	glm::vec4 ScreenParams;	 // x: 1 / width, y: 1 / height, z: 1 when ambient occlusion is bound, w: the time
	glm::vec4 LocalLightParams; // FLocalLighting::GetViewParams
	glm::vec4 Background;		// rgb: the camera's clear colour
	glm::vec4 FogColor;			// a: the most there is of it, 0 without fog
	glm::vec4 FogParams;		// x: density at the camera's height, y: falloff with the height, z: where it begins
	glm::vec4 FogGlow;			// rgb: added to its colour towards the directional light
};

/** FObjectData::Flags: the surface is blended. The bits below are the map channels (see PackMapChannels). */
constexpr uint32 BlendedFlag = 1u << 6;

static_assert(sizeof(FViewConstants) == 624, "FViewConstants must match the std140 layout in the shaders");
static_assert(sizeof(FObjectData) == 144, "FObjectData must match the std430 layout in the shaders");

/** Every Vulkan device can read a buffer of 128 MB. */
constexpr uint32 MaxObjects = (1u << 27) / static_cast<uint32>(sizeof(FObjectData));

// The FSilhouette push constant block in Silhouette.vert is a matrix from the world to clip space.
constexpr uint32 SilhouetteConstantsSize = static_cast<uint32>(sizeof(glm::mat4));

/** What gives off the light of a mesh whose material cannot be used: nothing in a scene looks like this by intention.
 */
constexpr glm::vec3 BrokenMaterialColor(1.0f, 0.0f, 1.0f);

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

// Must match the FTonemap push constant block in Tonemap.glsl.
struct FTonemapConstants
{
	float Exposure;
	uint32 Mode;
	uint32 bEncodeSRGB;
	uint32 NumSamples;
};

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

static_assert(MaxShadowCascades == 4, "FViewConstants has room for the values of 4 cascades");

void SetSampleCount(nvrhi::TextureDesc& Desc, uint32 NumSamples)
{
	Desc.sampleCount = NumSamples;
	Desc.dimension = NumSamples > 1 ? nvrhi::TextureDimension::Texture2DMS : nvrhi::TextureDimension::Texture2D;
}

/** Grows Min/Max to hold Local moved by Model. */
void AddTransformedBounds(const FBounds& Local, const glm::mat4& Model, glm::vec3& Min, glm::vec3& Max)
{
	const FBounds World = Local.TransformedBy(Model);
	Min = glm::min(Min, World.Min);
	Max = glm::max(Max, World.Max);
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

FObjectData MakeObjectData(const FMeshDraw& Draw, bool bHasNormalMap)
{
	const FMeshRendererComponent& Material = *Draw.Material;
	FObjectData Object{};
	Object.World = Draw.World;
	// Not negative, so that a cutoff of 0 leaves out nothing.
	const glm::vec4 BaseColor = Material.BaseColor * Draw.Tint;
	Object.BaseColor = glm::vec4(glm::vec3(BaseColor), std::max(BaseColor.a, 0.0f));
	Object.UVScale = Material.UVScale;
	Object.Flags = PackMapChannels(Material) | (Draw.IsBlended() ? BlendedFlag : 0u);
	Object.AlphaCutoff = Draw.AlphaMode == EAlphaMode::Opaque ? 0.0f : Draw.AlphaCutoff;
	// A normal scale of 0 tells the shader to skip the normal map, so meshes without one shade as if there were none.
	const float NormalScale = bHasNormalMap ? std::max(Material.NormalScale, 0.0f) : 0.0f;
	Object.Material =
		glm::vec4(Material.Metallic, Material.Roughness, Material.bReceiveShadows ? 1.0f : 0.0f, NormalScale);
	Object.Emissive = glm::max(Material.EmissiveColor, glm::vec3(0.0f)) * std::max(Material.EmissiveIntensity, 0.0f);
	Object.CustomData = Material.CustomData;
	if (Draw.bBroken)
	{
		Object.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		Object.Emissive = BrokenMaterialColor;
	}
	return Object;
}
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
	AlphaTestPixelShader =
		Device.CreateShader(nvrhi::ShaderType::Pixel, AlphaTest_frag_spv, sizeof(AlphaTest_frag_spv));
	SilhouetteVertexShader =
		Device.CreateShader(nvrhi::ShaderType::Vertex, Silhouette_vert_spv, sizeof(Silhouette_vert_spv));
	SurfaceVertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Surface_vert_spv, sizeof(Surface_vert_spv));
	if (!VertexShader || !PixelShader || !AlphaTestPixelShader || !SilhouetteVertexShader || !SurfaceVertexShader)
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
		nvrhi::VertexAttributeDesc()
			.setName("OBJECT")
			.setFormat(nvrhi::Format::R32_UINT)
			.setBufferIndex(1)
			.setElementStride(sizeof(uint32))
			.setIsInstanced(true),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, static_cast<uint32>(std::size(Attributes)), VertexShader);
	const nvrhi::VertexAttributeDesc SilhouetteAttributes[] = {Attributes[0], Attributes[2], Attributes[4]};
	SilhouetteInputLayout = NvDevice->createInputLayout(
		SilhouetteAttributes, static_cast<uint32>(std::size(SilhouetteAttributes)), SilhouetteVertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(2));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(2));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(3));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4));
	FLocalLighting::AddToLayout(LayoutDesc);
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
	nvrhi::BindingLayoutDesc SilhouetteLayoutDesc =
		MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	// The shaders of materials may ask where the camera is, in shadow maps too. The matrix is that of the image.
	SilhouetteLayoutDesc.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0));
	SilhouetteLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(1, SilhouetteConstantsSize));
	SilhouetteLayoutDesc.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4));
	SilhouetteLayoutDesc.setRegisterSpaceAndDescriptorSet(0);
	SilhouetteBindingLayout = NvDevice->createBindingLayout(SilhouetteLayoutDesc);

	ViewConstants = NvDevice->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
		static_cast<uint32_t>(sizeof(FViewConstants)), "View Constants", 16));

	Sampler = NvDevice->createSampler(nvrhi::SamplerDesc()
										  .setAllFilters(true)
										  .setAllAddressModes(nvrhi::SamplerAddressMode::Wrap)
										  .setMaxAnisotropy(std::min(Device.GetMaxAnisotropy(), MaxAnisotropy)));

	ClampSampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));

	FullscreenVertexShader =
		Device.CreateShader(nvrhi::ShaderType::Vertex, Fullscreen_vert_spv, sizeof(Fullscreen_vert_spv));
	TonemapPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Tonemap_frag_spv, sizeof(Tonemap_frag_spv));
	TonemapResolvePixelShader =
		Device.CreateShader(nvrhi::ShaderType::Pixel, TonemapResolve_frag_spv, sizeof(TonemapResolve_frag_spv));
	DepthResolvePixelShader =
		Device.CreateShader(nvrhi::ShaderType::Pixel, DepthResolve_frag_spv, sizeof(DepthResolve_frag_spv));
	nvrhi::BindingLayoutDesc DepthResolveLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	DepthResolveLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	DepthResolveBindingLayout = NvDevice->createBindingLayout(DepthResolveLayoutDesc);
	nvrhi::BindingLayoutDesc TonemapLayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FTonemapConstants)));
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	TonemapLayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	TonemapBindingLayout = NvDevice->createBindingLayout(TonemapLayoutDesc);
	if (!FullscreenVertexShader || !TonemapPixelShader || !TonemapResolvePixelShader || !DepthResolvePixelShader ||
		!DepthResolveBindingLayout || !TonemapBindingLayout || !ClampSampler)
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

	NumSamples = Device.GetSupportedSampleCount(NumSamples);
	CommandList = NvDevice->createCommandList();
	if (!SSAOPixelShader || !SSAOBlurPixelShader || !SSAOBindingLayout || !SSAOBlurBindingLayout ||
		!CreateAmbientOcclusionTextures(1, 1) || !ShadowSampler || !SilhouetteInputLayout || !SilhouetteBindingLayout ||
		!CreateShadowResources(ShadowMapSize) || !EnvironmentSampler || !SkyPixelShader || !InputLayout ||
		!ViewBindingLayout || !MaterialBindingLayout || !ViewConstants || !Sampler || !CommandList ||
		!EnsureObjectBuffers())
	{
		return false;
	}

	LocalLighting = FLocalLighting::Create(Device);
	Materials = FMaterialLibrary::Create(Device, Sampler);
	if (LocalLighting == nullptr || Materials == nullptr)
	{
		return false;
	}
	// With no environment, shaders still need something bound at the environment slot.
	DummyEnvironment = UploadEnvironmentTexture({FHdrImage::CreateSolid(1, 1, glm::vec3(0.0f))}, "Dummy Environment");
	BoundEnvironment = DummyEnvironment;
	const auto MakeSolid = [this](const FColor8& Color, const char* DebugName)
	{ return UploadTexture(PrepareTexture(FImageData::CreateSolid(1, 1, Color), false), DebugName); };
	WhiteTexture = MakeSolid(FColor8{255, 255, 255, 255}, "White");
	FlatNormalTexture = MakeSolid(FColor8{128, 128, 255, 255}, "Flat Normal");
	RebuildBindingSets(BoundEnvironment);
	if (!DummyEnvironment || !WhiteTexture || !FlatNormalTexture || !ViewBindingSet)
	{
		return false;
	}
	Skinner = FMeshSkinner::Create(Device);
	WidgetRenderer = FWidgetRenderer::Create(Device, WhiteTexture);
	return Skinner != nullptr && WidgetRenderer != nullptr;
}

FPreparedTexture FRenderer::PrepareTexture(FImageData Image, bool bGenerateMips, bool bSRGB)
{
	FPreparedTexture Prepared;
	Prepared.bSRGB = bSRGB;
	if (Image.IsValid())
	{
		Prepared.Levels = bGenerateMips ? GenerateMipChain(Image) : std::vector<FImageData>();
		Prepared.Levels.insert(Prepared.Levels.begin(), std::move(Image));
	}
	return Prepared;
}

nvrhi::TextureHandle FRenderer::UploadTexture(const FPreparedTexture& Prepared, const char* DebugName)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();

	nvrhi::TextureDesc Desc;
	Desc.width = Prepared.Levels[0].Width;
	Desc.height = Prepared.Levels[0].Height;
	Desc.mipLevels = static_cast<uint32>(Prepared.Levels.size());
	Desc.format = Prepared.bSRGB ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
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
	for (uint32 Level = 0; Level < Desc.mipLevels; ++Level)
	{
		const FImageData& Image = Prepared.Levels[Level];
		CommandList->writeTexture(Texture, 0, Level, Image.Pixels.data(), static_cast<size_t>(Image.Width) * 4);
	}
	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return Texture;
}

const FRenderer::FMaterialSet* FRenderer::GetMaterialSet(const FMeshRendererComponent& Material)
{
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
	const auto Found = MaterialSets.find(Ids);
	if (Found != MaterialSets.end())
	{
		return &Found->second;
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
	const uint32 Index = static_cast<uint32>(MaterialSets.size());
	return &MaterialSets.emplace(Ids, FMaterialSet{std::move(Set), Index}).first->second;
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
	OcclusionDepthSource = SceneDepth;

	nvrhi::BindingSetDesc SSAOSet;
	SSAOSet.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FSSAOConstants)));
	SSAOSet.addItem(nvrhi::BindingSetItem::Texture_SRV(0, SceneDepth));
	SSAOSet.addItem(nvrhi::BindingSetItem::Sampler(0, ShadowSampler));
	SSAOBindingSet = NvDevice->createBindingSet(SSAOSet, SSAOBindingLayout);

	const auto MakeBlurSet = [&](nvrhi::ITexture* Source)
	{
		nvrhi::BindingSetDesc Set;
		Set.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FBlurConstants)));
		Set.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Source));
		Set.addItem(nvrhi::BindingSetItem::Texture_SRV(1, SceneDepth));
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
													 const char* DebugName,
													 bool bWritesDepth)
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
	// Depth is written only where it is tested too.
	Desc.renderState.depthStencilState.depthTestEnable = bWritesDepth;
	Desc.renderState.depthStencilState.depthWriteEnable = bWritesDepth;
	Desc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::Always;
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
	Desc.arraySize = MaxShadowCascades;
	Desc.dimension = nvrhi::TextureDimension::Texture2DArray;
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
	for (uint32 Cascade = 0; Cascade < MaxShadowCascades; ++Cascade)
	{
		ShadowFramebuffers[Cascade] = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
			nvrhi::FramebufferAttachment().setTexture(ShadowMap).setArraySlice(Cascade)));
		if (!ShadowFramebuffers[Cascade])
		{
			return false;
		}
	}
	return true;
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

void FRenderer::SetAntiAliasing(uint32 MaxSamples)
{
	const uint32 Supported = Device.GetSupportedSampleCount(MaxSamples);
	if (Supported == NumSamples)
	{
		return;
	}
	Device.GetDevice()->waitForIdle();
	NumSamples = Supported;
	// Made again for the next image: what has samples, what reads that (which would keep the memory of it), and the
	// pipelines for both.
	DepthTexture = nullptr;
	SceneDepth = nullptr;
	SceneDepthFramebuffer = nullptr;
	DepthResolveBindingSet = nullptr;
	HdrTexture = nullptr;
	TonemapBindingSet = nullptr;
	MeshPipelines.clear();
	SkyPipelines.clear();
	TonemapPipelines.clear();
}

void FRenderer::RebuildBindingSets(nvrhi::ITexture* Environment)
{
	BoundEnvironment = Environment;
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, ViewConstants));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Environment));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(1, EnvironmentSampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, ShadowMap));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(2, ShadowSampler));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(3, OcclusionTexture));
	SetDesc.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(4, ObjectBuffer));
	LocalLighting->AddToSet(SetDesc);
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
	return CreateEnvironment(PrepareEnvironment(Image, MaxWidth));
}

FPreparedEnvironment FRenderer::PrepareEnvironment(const FHdrImage& Image, uint32 MaxWidth)
{
	FPreparedEnvironment Prepared;
	if (!Image.IsValid())
	{
		return Prepared;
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
	Prepared.Levels = BuildPrefilteredEnvironmentChain(Reduced, MaxLevels);
	Prepared.Irradiance = PackSH9ForShader(ProjectToSH9(ForSH));
	return Prepared;
}

FEnvironmentId FRenderer::CreateEnvironment(const FPreparedEnvironment& Prepared)
{
	if (Prepared.Levels.empty())
	{
		PP_LOG(Renderer, Error, "CreateEnvironment called with an invalid image");
		return InvalidEnvironmentId;
	}
	FGpuEnvironment Environment;
	Environment.Texture = UploadEnvironmentTexture(Prepared.Levels, "Environment");
	if (!Environment.Texture)
	{
		return InvalidEnvironmentId;
	}
	Environment.SH = Prepared.Irradiance;
	Environment.HighestMip = static_cast<float>(Prepared.Levels.size() - 1);
	Environments.push_back(std::move(Environment));
	return static_cast<FEnvironmentId>(Environments.size() - 1);
}

bool FRenderer::IsValidEnvironment(FEnvironmentId Id) const
{
	return Id < Environments.size();
}

FFontId FRenderer::LoadFont(std::vector<uint8> Data, std::string Name)
{
	return WidgetRenderer->LoadFont(std::move(Data), std::move(Name));
}

bool FRenderer::IsValidFont(FFontId Id) const
{
	return WidgetRenderer->IsValidFont(Id);
}

FTextureId FRenderer::CreateTexture(const FImageData& Image, bool bGenerateMips, bool bSRGB)
{
	return CreateTexture(PrepareTexture(Image, bGenerateMips, bSRGB));
}

FTextureId FRenderer::CreateTexture(const FPreparedTexture& Prepared)
{
	if (Prepared.Levels.empty())
	{
		PP_LOG(Renderer, Error, "CreateTexture called with an invalid image");
		return InvalidTextureId;
	}
	nvrhi::TextureHandle Texture = UploadTexture(Prepared, "Texture");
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

FMaterialId FRenderer::CreateMaterial(const FMaterialInstance& Material, std::span<const FTextureId> MaterialTextures)
{
	CommandList->open();
	const FMaterialId Id = Materials->Add(Material, FindTextures(Material, MaterialTextures), *CommandList);
	CommandList->close();
	Device.GetDevice()->executeCommandList(CommandList);
	return Id;
}

bool FRenderer::ReplaceMaterial(FMaterialId Id,
								const FMaterialInstance& Material,
								std::span<const FTextureId> MaterialTextures)
{
	if (!IsValidMaterial(Id))
	{
		return false;
	}
	CommandList->open();
	const std::optional<uint32> OldProgram =
		Materials->Replace(Id, Material, FindTextures(Material, MaterialTextures), *CommandList);
	CommandList->close();
	Device.GetDevice()->executeCommandList(CommandList);
	if (OldProgram)
	{
		std::erase_if(MeshPipelines,
					  [&OldProgram](const auto& Pipeline) { return Pipeline.first >> ProgramKeyShift == *OldProgram; });
	}
	return true;
}

std::vector<nvrhi::ITexture*> FRenderer::FindTextures(const FMaterialInstance& Material,
													  std::span<const FTextureId> MaterialTextures) const
{
	std::vector<nvrhi::ITexture*> Found;
	const size_t NumTextures = Material.Material != nullptr ? Material.Material->Textures.size() : 0;
	for (size_t Index = 0; Index < NumTextures; ++Index)
	{
		const FTextureId Id = Index < MaterialTextures.size() ? MaterialTextures[Index] : InvalidTextureId;
		const bool bNormal = Material.Material->Textures[Index].Kind == EMaterialTextureKind::Normal;
		Found.push_back(IsValidTexture(Id) ? Textures[Id].Get() : (bNormal ? FlatNormalTexture : WhiteTexture).Get());
	}
	if (Found.empty())
	{
		// For the places that no texture of the material fills.
		Found.push_back(WhiteTexture);
	}
	return Found;
}

bool FRenderer::IsValidMaterial(FMaterialId Id) const
{
	return Materials->Find(Id) != nullptr;
}

std::shared_ptr<const FCompiledMaterial> FRenderer::GetCompiledMaterial(FMaterialId Id) const
{
	const FGpuMaterial* const Material = Materials->Find(Id);
	return Material != nullptr ? Material->Source : nullptr;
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
	Mesh.Bounds = Data.ComputeBounds();
	std::vector<uint32> Indices = Data.Indices;
	Mesh.Levels.push_back({0, static_cast<uint32>(Data.Indices.size()), 0.0f, {}});
	for (const FMeshLevel& Level : Data.Levels)
	{
		const uint32 NumIndices = static_cast<uint32>(Level.Indices.size());
		const bool bCanHide = NumIndices / 3 <= MaxTrianglesOfOccluder;
		Mesh.Levels.push_back({static_cast<uint32>(Indices.size()),
							   NumIndices,
							   Level.Error,
							   bCanHide ? Level.Indices : std::vector<uint32>()});
		Indices.insert(Indices.end(), Level.Indices.begin(), Level.Indices.end());
	}

	nvrhi::BufferDesc VertexDesc;
	VertexDesc.byteSize = Data.Vertices.size() * sizeof(FVertex);
	VertexDesc.isVertexBuffer = true;
	// The skinner reads them.
	VertexDesc.canHaveRawViews = Data.IsSkinned();
	VertexDesc.debugName = "Mesh Vertices";
	VertexDesc.initialState = nvrhi::ResourceStates::VertexBuffer;
	VertexDesc.keepInitialState = true;
	Mesh.VertexBuffer = NvDevice->createBuffer(VertexDesc);

	nvrhi::BufferDesc IndexDesc;
	IndexDesc.byteSize = Indices.size() * sizeof(uint32);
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
	CommandList->writeBuffer(Mesh.IndexBuffer, Indices.data(), IndexDesc.byteSize);
	const bool bSkinReady =
		!Data.IsSkinned() ||
		Skinner->AddMesh(*CommandList, static_cast<FMeshId>(Meshes.size()), Data, Mesh.VertexBuffer);
	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	if (!bSkinReady)
	{
		return InvalidMeshId;
	}

	Mesh.Geometry.Positions.reserve(Data.Vertices.size());
	for (const FVertex& Vertex : Data.Vertices)
	{
		Mesh.Geometry.Positions.push_back(Vertex.Position);
	}
	Mesh.Geometry.Indices = Data.Indices;

	Meshes.push_back(std::move(Mesh));
	return static_cast<FMeshId>(Meshes.size() - 1);
}

const FMeshGeometry* FRenderer::GetMeshGeometry(FMeshId Id) const
{
	return IsValidMesh(Id) ? &Meshes[Id].Geometry : nullptr;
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
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	if (NumSamples == 1)
	{
		DepthTexture = NvDevice->createTexture(Desc);
		SceneDepth = DepthTexture;
		return DepthTexture != nullptr;
	}
	SceneDepth = NvDevice->createTexture(Desc);
	SetSampleCount(Desc, NumSamples);
	Desc.debugName = "Scene Depth Samples";
	DepthTexture = NvDevice->createTexture(Desc);
	if (DepthTexture && SceneDepth)
	{
		SceneDepthFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(SceneDepth));
		DepthResolveBindingSet = NvDevice->createBindingSet(
			nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::Texture_SRV(0, DepthTexture)),
			DepthResolveBindingLayout);
		if (SceneDepthFramebuffer && DepthResolveBindingSet &&
			GetPostPipeline(DepthResolvePipeline,
							DepthResolvePixelShader,
							DepthResolveBindingLayout,
							SceneDepthFramebuffer,
							"depth resolve",
							true) != nullptr)
		{
			return true;
		}
	}
	// So that the next image tries again.
	DepthTexture = nullptr;
	return false;
}

bool FRenderer::PrepareParticles(const FScene& Scene, const FFrustum& Frustum, const glm::mat4& CameraToWorld)
{
	if (ParticleRenderer == nullptr)
	{
		bool bHasParticles = false;
		Scene.GetRegistry().ForEach<FParticleSystemComponent>([&bHasParticles](FEntity, const FParticleSystemComponent&)
															  { bHasParticles = true; });
		Scene.GetRegistry().ForEach<FTrailComponent>([&bHasParticles](FEntity, const FTrailComponent&)
													 { bHasParticles = true; });
		if (!bHasParticles)
		{
			return true;
		}
		ParticleRenderer = FParticleRenderer::Create(
			Device, ViewBindingLayout, UploadTexture(PrepareTexture(MakeParticleDot()), "Particle Dot"));
		if (ParticleRenderer == nullptr)
		{
			return false;
		}
	}
	return ParticleRenderer->Prepare(
		Scene, Frustum, Occlusion, CameraToWorld, FParticleTarget{*HdrTexture, *DepthTexture}, Textures);
}

void FRenderer::ResolveDepth()
{
	if (SceneDepth == DepthTexture)
	{
		return;
	}
	const nvrhi::TextureDesc& Desc = SceneDepth->getDesc();
	nvrhi::GraphicsState State;
	State.pipeline = DepthResolvePipeline;
	State.framebuffer = SceneDepthFramebuffer;
	State.bindings = {DepthResolveBindingSet};
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(Desc.width), static_cast<float>(Desc.height)));
	CommandList->setGraphicsState(State);
	nvrhi::DrawArguments FullscreenDraw;
	FullscreenDraw.vertexCount = 3;
	CommandList->draw(FullscreenDraw);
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
	SetSampleCount(Desc, NumSamples);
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
	Desc.PS = NumSamples > 1 ? TonemapResolvePixelShader : TonemapPixelShader;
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

uint32 FRenderer::GetMeshPipelineKey(EMeshPass Pass, const FMeshDraw& Draw)
{
	const bool bSolid = Draw.AlphaMode == EAlphaMode::Opaque;
	const bool bAlphaTest = (Pass == EMeshPass::Prepass || Pass == EMeshPass::Shadow) && !bSolid;
	const bool bBlended = Pass == EMeshPass::Color && Draw.IsBlended();
	// Single sided planes must be able to cast shadows too, so nothing is culled in the shadow map.
	const bool bBothSides = Draw.bDoubleSided || Pass == EMeshPass::Shadow;
	// Where both sides are drawn, only the colour pass asks which one it is.
	const bool bClockwise = Draw.bMirrored && (!bBothSides || Pass == EMeshPass::Color);
	// What a solid surface is made of matters to the colour pass alone.
	const bool bGraph = Draw.Graph != nullptr && (Pass == EMeshPass::Color || !bSolid);
	return static_cast<uint32>(Pass) | (bClockwise ? ClockwiseKey : 0u) | (bBothSides ? BothSidesKey : 0u) |
		   (bAlphaTest ? AlphaTestKey : 0u) | (bBlended ? BlendedKey : 0u) |
		   (Draw.GroundSet != nullptr && Pass == EMeshPass::Color ? GroundKey : 0u) |
		   (bGraph ? Draw.Graph->Program << ProgramKeyShift : 0u);
}

nvrhi::IGraphicsPipeline* FRenderer::GetMeshPipeline(uint32 Key, nvrhi::IFramebuffer* Framebuffer)
{
	const auto Found = MeshPipelines.find(Key);
	if (Found != MeshPipelines.end())
	{
		return Found->second;
	}

	const EMeshPass Pass = static_cast<EMeshPass>(Key & PassKeyMask);
	const bool bBlended = (Key & BlendedKey) != 0;
	const uint32 Program = Key >> ProgramKeyShift;
	nvrhi::GraphicsPipelineDesc Desc;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	if (Pass == EMeshPass::Color || Pass == EMeshPass::Prepass)
	{
		Desc.inputLayout = InputLayout;
		Desc.VS = VertexShader; // the same in both, which keeps their depths bit identical
		Desc.bindingLayouts = {ViewBindingLayout};
	}
	else
	{
		Desc.inputLayout = Program != 0 ? InputLayout : SilhouetteInputLayout;
		Desc.VS = Program != 0 ? SurfaceVertexShader : SilhouetteVertexShader;
		Desc.bindingLayouts = {SilhouetteBindingLayout};
	}
	EMaterialShader GraphShader = EMaterialShader::Color;
	switch (Pass)
	{
		case EMeshPass::Color:
			Desc.PS = (Key & GroundKey) != 0 ? LandscapeRenderer->GetPixelShader() : PixelShader.Get();
			break;
		case EMeshPass::Prepass:
		case EMeshPass::Shadow:
			// Solid surfaces need no pixel shader to write depth. Those with holes do, to leave the holes out.
			Desc.PS = (Key & AlphaTestKey) != 0 ? AlphaTestPixelShader : nullptr;
			GraphShader = EMaterialShader::AlphaTest;
			break;
		case EMeshPass::Pick:
			Desc.PS = PickPixelShader;
			GraphShader = EMaterialShader::Pick;
			break;
		case EMeshPass::OutlineMask:
			Desc.PS = OutlineMaskPixelShader;
			GraphShader = EMaterialShader::OutlineMask;
			break;
	}
	if (Program != 0)
	{
		Desc.PS = Materials->GetShader(Program, GraphShader);
		Desc.bindingLayouts.push_back(Materials->GetLayout());
	}
	else if ((Key & GroundKey) != 0)
	{
		Desc.bindingLayouts.push_back(LandscapeRenderer->GetLookLayout());
		Desc.bindingLayouts.push_back(LandscapeRenderer->GetTileLayout());
	}
	else if (ReadsMaterial(Key))
	{
		Desc.bindingLayouts.push_back(MaterialBindingLayout);
	}
	nvrhi::RasterState& Raster = Desc.renderState.rasterState;
	Raster.cullMode = (Key & BothSidesKey) != 0 ? nvrhi::RasterCullMode::None : nvrhi::RasterCullMode::Back;
	Raster.frontCounterClockwise = (Key & ClockwiseKey) == 0;
	nvrhi::DepthStencilState& Depth = Desc.renderState.depthStencilState;
	// The outline shows the whole silhouette, hidden parts too.
	Depth.depthTestEnable = Pass != EMeshPass::OutlineMask;
	Depth.depthWriteEnable = Pass != EMeshPass::OutlineMask && !bBlended;
	// LessOrEqual so the colour pass accepts the depths the pre-pass already wrote.
	Depth.depthFunc = Pass == EMeshPass::Color ? nvrhi::ComparisonFunc::LessOrEqual : nvrhi::ComparisonFunc::Less;
	if (bBlended)
	{
		nvrhi::BlendState::RenderTarget& Blend = Desc.renderState.blendState.targets[0];
		Blend.blendEnable = true;
		Blend.srcBlend = nvrhi::BlendFactor::SrcAlpha;
		Blend.destBlend = nvrhi::BlendFactor::InvSrcAlpha;
		Blend.srcBlendAlpha = nvrhi::BlendFactor::One;
		Blend.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
	}

	nvrhi::GraphicsPipelineHandle Pipeline =
		Device.GetDevice()->createGraphicsPipeline(Desc, Framebuffer->getFramebufferInfo());
	if (!Pipeline)
	{
		PP_LOG(Renderer, Error, "Failed to create a mesh pipeline");
		return nullptr;
	}
	return MeshPipelines.emplace(Key, std::move(Pipeline)).first->second;
}

bool FRenderer::ReadsMaterial(uint32 PipelineKey)
{
	const EMeshPass Pass = static_cast<EMeshPass>(PipelineKey & PassKeyMask);
	// Every pixel shader does, if only for the alpha.
	return (Pass != EMeshPass::Prepass && Pass != EMeshPass::Shadow) || (PipelineKey & AlphaTestKey) != 0;
}

bool FRenderer::GatherDraws(const FScene& Scene, const FCameraView& View, uint32 ImageHeight)
{
	Draws.clear();
	DrawOrder.clear();
	Objects.clear();
	Instances.clear();
	if (!Skinner->Prepare(Scene))
	{
		return false;
	}

	/** In every pass, the meshes that can be drawn together have the same key but for the index, or for the material.
	 */
	struct FSortKey
	{
		uint32 Kind;
		uint32 Program;
		FMeshId MeshId;
		uint32 Level;
		uint32 Pose;
		uint32 Material;
		uint32 Index;

		std::strong_ordering operator<=>(const FSortKey&) const = default;
	};
	std::vector<FSortKey> Keys;
	const glm::vec3 Eye(View.CameraToWorld[3]);
	// How many pixels something is high for each metre that it is high and metre that it is away.
	const float PixelsAtOneMetre =
		0.5f * static_cast<float>(ImageHeight) * std::abs(View.Camera.GetProjectionMatrix(1.0f)[1][1]);
	bool bComplete = true;
	const FMaterialSet* const PlainSet = GetMaterialSet(FMeshRendererComponent{});
	if (PlainSet == nullptr)
	{
		return false;
	}
	// Null for one that is too far away. It is valid until the next is added.
	const auto AddDraw = [&](FEntity Entity,
							 const FGpuMesh& Mesh,
							 const FMeshRendererComponent& Material,
							 const FMaterialSet& MaterialSet,
							 const FPosedMesh* Posed,
							 const glm::mat4& World,
							 const glm::vec4& Tint) -> FMeshDraw*
	{
		const FBounds& Bounds = Posed != nullptr ? Posed->Bounds : Mesh.Bounds;
		const float Scale = std::sqrt(
			std::max({glm::dot(World[0], World[0]), glm::dot(World[1], World[1]), glm::dot(World[2], World[2])}));
		const float Radius = 0.5f * glm::length(Bounds.GetExtent()) * Scale;
		const float ToMiddle = glm::distance(Eye, glm::vec3(World * glm::vec4(Bounds.GetCenter(), 1.0f)));
		const float Distance = std::max(ToMiddle - Radius, 0.0f);
		if (Material.MaxDrawDistance > 0.0f && Distance > Material.MaxDrawDistance)
		{
			return nullptr;
		}
		// All passes draw the same level: another one's shadow would lie on a surface here and there.
		uint32 Level = static_cast<uint32>(Mesh.Levels.size()) - 1;
		while (Level > 0 && !(Mesh.Levels[Level].Error * Scale * PixelsAtOneMetre <= MaxLevelError * Distance))
		{
			--Level;
		}

		const uint32 Index = static_cast<uint32>(Draws.size());
		const FGpuMaterial* const Graph = Materials->Find(Material.MaterialId);
		FMeshDraw& Draw = Draws.emplace_back();
		Draw.Entity = Entity;
		Draw.Material = &Material;
		Draw.AlphaMode = Material.AlphaMode;
		Draw.AlphaCutoff = Material.AlphaCutoff;
		Draw.bDoubleSided = Material.bDoubleSided;
		if (Graph != nullptr)
		{
			Draw.bBroken = Graph->Program == 0;
			Draw.Graph = Draw.bBroken ? nullptr : Graph;
			Draw.AlphaMode = Draw.bBroken ? EAlphaMode::Opaque : Graph->Source->AlphaMode;
			Draw.AlphaCutoff = Draw.bBroken ? 0.0f : Graph->Source->AlphaCutoff;
			Draw.bDoubleSided = Draw.bBroken || Graph->Source->bTwoSided;
		}
		Draw.Mesh = &Mesh;
		Draw.Posed = Posed;
		Draw.Bounds = Bounds;
		Draw.Level = Level;
		Draw.Distance = Distance;
		Draw.Radius = Radius;
		Draw.World = World;
		Draw.Tint = Tint;
		Draw.bMirrored = IsMirrored(World);
		// Its own textures have no part in how it looks.
		const FMaterialSet& Set = Graph != nullptr ? *PlainSet : MaterialSet;
		Draw.MaterialSet = Set.Set;
		const uint32 Kind =
			static_cast<uint32>(Draw.AlphaMode) << 2 | (Draw.bDoubleSided ? 2u : 0u) | (Draw.bMirrored ? 1u : 0u);
		const uint32 Program = Draw.Graph != nullptr ? Draw.Graph->Program : 0u;
		const uint32 Pose = Posed != nullptr ? Posed->FirstVertex + 1 : 0u;
		Keys.push_back({Kind,
						Program,
						Material.MeshId,
						Level,
						Pose,
						Draw.Graph != nullptr ? Material.MaterialId : Set.Index,
						Index});
		return &Draw;
	};
	Scene.GetRegistry().ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent& Material)
		{
			if (!IsValidMesh(Material.MeshId))
			{
				return;
			}
			const FMaterialSet* MaterialSet = GetMaterialSet(Material);
			if (MaterialSet == nullptr)
			{
				bComplete = false;
				return;
			}
			AddDraw(Entity,
					Meshes[Material.MeshId],
					Material,
					*MaterialSet,
					Skinner->Find(Entity),
					Scene.GetWorldMatrix(Entity),
					glm::vec4(1.0f));
		});
	const auto AddTile = [&](FEntity Entity,
							 const FLandscapeTileDraw& Tile,
							 nvrhi::IBindingSet* Look,
							 const FMeshRendererComponent& Material)
	{
		const glm::mat4 World = glm::translate(Scene.GetWorldMatrix(Entity), Tile.Offset);
		if (FMeshDraw* Draw = AddDraw(Entity, *Tile.Mesh, Material, *PlainSet, nullptr, World, glm::vec4(1.0f)))
		{
			Draw->GroundSet = Look;
			Draw->TileSet = Tile.TileSet;
		}
	};
	bComplete = bComplete && GatherLandscapes(Scene, AddTile);
	ParticleMaterials.clear();
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, const FParticleSystemComponent& System)
		{
			if (System.Particles.empty() || !IsValidMesh(System.MeshId))
			{
				return;
			}
			FMeshRendererComponent& Material = ParticleMaterials.emplace_back();
			Material.MeshId = System.MeshId;
			Material.TextureId = System.TextureId;
			Material.Metallic = System.Metallic;
			Material.Roughness = System.Roughness;
			const FMaterialSet* MaterialSet = GetMaterialSet(Material);
			if (MaterialSet == nullptr)
			{
				bComplete = false;
				return;
			}
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			for (const FParticle& Particle : System.Particles)
			{
				const glm::vec3 Color = MakeParticleSprite(System, Particle, World).Color;
				const glm::mat4 Matrix = MakeParticleMatrix(System, Particle, World);
				// One that has shrunk to nothing has no normals either.
				if (std::abs(glm::determinant(glm::mat3(Matrix))) > 1e-18f)
				{
					AddDraw(
						Entity, Meshes[System.MeshId], Material, *MaterialSet, nullptr, Matrix, glm::vec4(Color, 1.0f));
				}
			}
		});
	std::sort(Keys.begin(), Keys.end());
	DrawOrder.reserve(Keys.size());
	for (const FSortKey& Key : Keys)
	{
		DrawOrder.push_back(Key.Index);
	}
	return bComplete;
}

bool FRenderer::GatherLandscapes(
	const FScene& Scene,
	const std::function<
		void(FEntity Entity, const FLandscapeTileDraw& Tile, nvrhi::IBindingSet* Look, const FMeshRendererComponent&)>&
		AddTile)
{
	LandscapeMaterials.clear();
	bool bAny = false;
	Scene.GetRegistry().ForEach<FLandscapeComponent>(
		[&](FEntity, const FLandscapeComponent& Component)
		{ bAny = bAny || Landscapes.Find(Component.LandscapeId) != nullptr; });
	if (!bAny && LandscapeRenderer == nullptr)
	{
		return true;
	}
	if (LandscapeRenderer == nullptr)
	{
		LandscapeRenderer = FLandscapeRenderer::Create(Device);
		if (LandscapeRenderer == nullptr)
		{
			return false;
		}
	}
	const auto FindTexture = [this](FTextureId Id, bool bNormalMap) -> nvrhi::ITexture*
	{ return IsValidTexture(Id) ? Textures[Id].Get() : (bNormalMap ? FlatNormalTexture.Get() : WhiteTexture.Get()); };
	bool bComplete = true;
	LandscapeRenderer->Begin();
	Scene.GetRegistry().ForEach<FLandscapeComponent>(
		[&](FEntity Entity, const FLandscapeComponent& Component)
		{
			const std::shared_ptr<const FLandscape> Landscape = Landscapes.Find(Component.LandscapeId);
			if (Landscape == nullptr)
			{
				return;
			}
			nvrhi::IBindingSet* const Look = LandscapeRenderer->PrepareLook(Entity, Component, FindTexture);
			if (Look == nullptr)
			{
				bComplete = false;
				return;
			}
			FMeshRendererComponent& Material = LandscapeMaterials.emplace_back();
			Material.bCastShadows = Component.bCastShadows;
			for (const FLandscapeTileDraw& Tile : LandscapeRenderer->Prepare(Component.LandscapeId, Landscape))
			{
				AddTile(Entity, Tile, Look, Material);
			}
		});
	LandscapeRenderer->End();
	return bComplete;
}

void FRenderer::FindHiddenDraws(const FCameraView& View, const glm::mat4& ViewProjection, uint32 Width, uint32 Height)
{
	Occlusion.Clear();
	uint32 NumVisible = 0;
	uint64 NumVisibleTriangles = 0;
	std::vector<uint32> Occluders;
	for (uint32 Index = 0; Index < Draws.size(); ++Index)
	{
		const FMeshDraw& Draw = Draws[Index];
		if (!Draw.bVisible)
		{
			continue;
		}
		const size_t NumTriangles = Draw.Mesh->GetOccluder(Draw.Level).size() / 3;
		++NumVisible;
		NumVisibleTriangles += Draw.Mesh->Levels[Draw.Level].NumIndices / 3;
		if (Draw.AlphaMode == EAlphaMode::Opaque && Draw.Posed == nullptr && NumTriangles > 0 &&
			NumTriangles <= MaxTrianglesOfOccluder && Draw.Radius > MinSizeOfOccluder * (Draw.Distance + Draw.Radius))
		{
			Occluders.push_back(Index);
		}
	}
	if (!bOcclusionCulling || Occluders.empty() || NumVisible < 2 ||
		(NumVisible < MinMeshesToFindHidden && NumVisibleTriangles < MinTrianglesToFindHidden))
	{
		return;
	}

	// The largest in the image, and of those the nearest first.
	const auto GetSize = [this](uint32 Index)
	{ return Draws[Index].Radius / (Draws[Index].Distance + Draws[Index].Radius); };
	std::stable_sort(Occluders.begin(), Occluders.end(), [&](uint32 A, uint32 B) { return GetSize(A) > GetSize(B); });
	size_t NumTriangles = 0;
	const auto FirstLeftOut = std::find_if(Occluders.begin(),
										   Occluders.end(),
										   [&](uint32 Index)
										   {
											   const FMeshDraw& Draw = Draws[Index];
											   NumTriangles += Draw.Mesh->GetOccluder(Draw.Level).size() / 3;
											   return NumTriangles > MaxTrianglesOfOccluders;
										   });
	Occluders.erase(FirstLeftOut, Occluders.end());
	const glm::vec3 Eye(View.CameraToWorld[3]);
	const auto GetMiddleDistance = [&](uint32 Index)
	{
		const FMeshDraw& Draw = Draws[Index];
		return glm::distance(Eye, glm::vec3(Draw.World * glm::vec4(Draw.Bounds.GetCenter(), 1.0f)));
	};
	std::vector<std::pair<float, uint32>> ByDistance;
	std::transform(Occluders.begin(),
				   Occluders.end(),
				   std::back_inserter(ByDistance),
				   [&](uint32 Index) { return std::pair(GetMiddleDistance(Index), Index); });
	std::sort(ByDistance.begin(), ByDistance.end());

	Occlusion.Begin(ViewProjection, Width, Height);
	for (const auto& [Distance, Index] : ByDistance)
	{
		const FMeshDraw& Draw = Draws[Index];
		Occlusion.AddOccluder(
			Draw.Mesh->Geometry.Positions, Draw.Mesh->GetOccluder(Draw.Level), Draw.World, Draw.bDoubleSided);
	}
	for (FMeshDraw& Draw : Draws)
	{
		Draw.bHidden = Draw.bVisible && Occlusion.IsHidden(Draw.Bounds, Draw.World);
		Draw.bVisible = Draw.bVisible && !Draw.bHidden;
	}
}

bool FRenderer::AddBatches(EMeshPass Pass,
						   std::span<const uint32> DrawIndices,
						   nvrhi::IFramebuffer* Framebuffer,
						   std::vector<FMeshBatch>& OutBatches)
{
	for (const uint32 Index : DrawIndices)
	{
		FMeshDraw& Draw = Draws[Index];
		if (Draw.Object == FMeshDraw::NoObject)
		{
			if (Objects.size() >= MaxObjects)
			{
				if (!bLoggedTooManyObjects)
				{
					bLoggedTooManyObjects = true;
					PP_LOG(Renderer, Warning, "More than %u meshes at once: the others are not drawn", MaxObjects);
				}
				continue;
			}
			Draw.Object = static_cast<uint32>(Objects.size());
			Objects.push_back(MakeObjectData(Draw, IsValidTexture(Draw.Material->NormalTextureId)));
		}

		const uint32 PipelineKey = GetMeshPipelineKey(Pass, Draw);
		const bool bGround = (PipelineKey & GroundKey) != 0;
		nvrhi::IBindingSet* MaterialSet = nullptr;
		if (PipelineKey >> ProgramKeyShift != 0)
		{
			MaterialSet = Draw.Graph->Set;
		}
		else if (ReadsMaterial(PipelineKey))
		{
			MaterialSet = bGround ? Draw.GroundSet : Draw.MaterialSet;
		}
		const FMeshBatch* const Last = OutBatches.empty() ? nullptr : &OutBatches.back();
		if (Last == nullptr || Last->PipelineKey != PipelineKey || Last->MaterialSet != MaterialSet ||
			Last->Mesh != Draw.Mesh || Last->Level != Draw.Level || Last->Posed != Draw.Posed)
		{
			FMeshBatch Batch;
			Batch.PipelineKey = PipelineKey;
			Batch.Pipeline = GetMeshPipeline(PipelineKey, Framebuffer);
			Batch.MaterialSet = MaterialSet;
			Batch.TileSet = bGround ? Draw.TileSet : nullptr;
			Batch.Mesh = Draw.Mesh;
			Batch.Level = Draw.Level;
			Batch.Posed = Draw.Posed;
			Batch.FirstInstance = static_cast<uint32>(Instances.size());
			if (Batch.Pipeline == nullptr)
			{
				return false;
			}
			OutBatches.push_back(Batch);
		}
		Instances.push_back(Draw.Object);
		++OutBatches.back().NumInstances;
	}
	return true;
}

bool FRenderer::EnsureObjectBuffers()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	if (!ObjectBuffer || ObjectBuffer->getDesc().byteSize < Objects.size() * sizeof(FObjectData))
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetBufferCapacity(static_cast<uint32>(Objects.size()), MaxObjects) * sizeof(FObjectData);
		Desc.structStride = sizeof(FObjectData);
		Desc.debugName = "Objects";
		Desc.initialState = nvrhi::ResourceStates::ShaderResource;
		Desc.keepInitialState = true;
		ObjectBuffer = NvDevice->createBuffer(Desc);
		if (!ObjectBuffer)
		{
			PP_LOG(Renderer, Error, "Failed to create the buffer for the scene's meshes");
			return false;
		}
		nvrhi::BindingSetDesc SilhouetteSetDesc;
		SilhouetteSetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, ViewConstants));
		SilhouetteSetDesc.addItem(nvrhi::BindingSetItem::PushConstants(1, SilhouetteConstantsSize));
		SilhouetteSetDesc.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(4, ObjectBuffer));
		SilhouetteBindingSet = NvDevice->createBindingSet(SilhouetteSetDesc, SilhouetteBindingLayout);
		if (BoundEnvironment != nullptr)
		{
			RebuildBindingSets(BoundEnvironment);
		}
	}
	if (!InstanceBuffer || InstanceBuffer->getDesc().byteSize < Instances.size() * sizeof(uint32))
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetBufferCapacity(static_cast<uint32>(Instances.size()), 1u << 31) * sizeof(uint32);
		Desc.isVertexBuffer = true;
		Desc.debugName = "Mesh Instances";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		InstanceBuffer = NvDevice->createBuffer(Desc);
	}
	return SilhouetteBindingSet && InstanceBuffer;
}

void FRenderer::UploadObjects()
{
	if (!Objects.empty())
	{
		CommandList->writeBuffer(ObjectBuffer, Objects.data(), Objects.size() * sizeof(FObjectData));
		CommandList->writeBuffer(InstanceBuffer, Instances.data(), Instances.size() * sizeof(uint32));
	}
}

void FRenderer::DrawBatches(nvrhi::GraphicsState& State,
							const std::vector<FMeshBatch>& Batches,
							const glm::mat4* ViewProjection)
{
	for (const FMeshBatch& Batch : Batches)
	{
		const FGpuMesh& Mesh = *Batch.Mesh;
		nvrhi::IBuffer* const Vertices = Batch.Posed != nullptr ? Skinner->GetVertexBuffer() : Mesh.VertexBuffer.Get();
		State.pipeline = Batch.Pipeline;
		State.bindings = {ViewProjection != nullptr ? SilhouetteBindingSet.Get() : ViewBindingSet.Get()};
		if (Batch.MaterialSet != nullptr)
		{
			State.bindings.push_back(Batch.MaterialSet);
		}
		if (Batch.TileSet != nullptr)
		{
			State.bindings.push_back(Batch.TileSet);
		}
		State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(Vertices).setSlot(0).setOffset(0),
							   nvrhi::VertexBufferBinding().setBuffer(InstanceBuffer).setSlot(1).setOffset(0)};
		State.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(Mesh.IndexBuffer).setFormat(nvrhi::Format::R32_UINT);
		CommandList->setGraphicsState(State);
		if (ViewProjection != nullptr)
		{
			CommandList->setPushConstants(ViewProjection, SilhouetteConstantsSize);
		}
		const FGpuMeshLevel& Level = Mesh.Levels[Batch.Level];
		nvrhi::DrawArguments Args;
		Args.vertexCount = Level.NumIndices;
		Args.startIndexLocation = Level.FirstIndex;
		Args.instanceCount = Batch.NumInstances;
		Args.startVertexLocation = Batch.Posed != nullptr ? Batch.Posed->FirstVertex : 0;
		Args.startInstanceLocation = Batch.FirstInstance;
		CommandList->drawIndexed(Args);
	}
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

	nvrhi::IDevice* NvDevice = Device.GetDevice();

	// The view: the caller's, or the scene's.
	const std::optional<FCameraView> CameraView = ViewOverride != nullptr ? *ViewOverride : Scene.GetCameraView();
	if (!CameraView)
	{
		CommandList->open();
		ClearColorTexture(*CommandList, ColorTarget, nvrhi::Color(0.05f, 0.06f, 0.08f, 1.0f));
		DrawWidgets(Scene, *ColorTarget, nullptr, nullptr);
		CommandList->close();
		NvDevice->executeCommandList(CommandList);
		return false;
	}
	const FCameraComponent& Camera = CameraView->Camera;
	const glm::mat4& CameraToWorld = CameraView->CameraToWorld;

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

	// ---- Ambient occlusion resources (sized to the target) ----
	nvrhi::FramebufferHandle DepthOnlyFramebuffer;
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
		if (OcclusionDepthSource != SceneDepth.Get())
		{
			RebuildAmbientOcclusionBindings();
		}
		DepthOnlyFramebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(DepthTexture));
		SSAOGraphicsPipeline =
			GetPostPipeline(SSAOPipeline, SSAOPixelShader, SSAOBindingLayout, OcclusionFramebuffer, "SSAO");
		BlurGraphicsPipeline = GetPostPipeline(
			SSAOBlurPipeline, SSAOBlurPixelShader, SSAOBlurBindingLayout, OcclusionFramebuffer, "SSAO blur");
		if (!DepthOnlyFramebuffer || !SSAOGraphicsPipeline || !BlurGraphicsPipeline || !SSAOBindingSet)
		{
			return false;
		}
	}

	// ---- Per view data ----
	const float Aspect = static_cast<float>(TargetDesc.width) / static_cast<float>(TargetDesc.height);
	const glm::mat4 View = glm::inverse(CameraToWorld);

	FViewConstants ViewData{};
	ViewData.ViewProjection = CameraView->GetViewProjectionMatrix(Aspect);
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
	const bool bEnvironmentIsBackground = ActiveEnvironment != nullptr && ActiveEnvironmentSettings.bDrawBackground;
	ViewData.EnvironmentParams.w = bEnvironmentIsBackground ? 1.0f : 0.0f;
	ViewData.Background = Camera.ClearColor;
	bool bFoundFog = false;
	FFogComponent Fog;
	float FogHeight = 0.0f;
	Registry.ForEach<FFogComponent>(
		[&](FEntity Entity, const FFogComponent& Component)
		{
			if (!bFoundFog)
			{
				bFoundFog = true;
				Fog = Component;
				FogHeight = Scene.GetWorldMatrix(Entity)[3].y;
			}
		});
	// Written so that what is no number is no fog either.
	bFoundFog = bFoundFog && Fog.Density > 0.0f && Fog.MaxOpacity > 0.0f;
	nvrhi::IGraphicsPipeline* SkyPipeline = nullptr;
	if (bEnvironmentIsBackground || bFoundFog)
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

	if (bFoundFog)
	{
		const float Falloff = std::max(Fog.HeightFalloff, 0.0f);
		// However far down the camera is, this has to be a number.
		const float Exponent = std::clamp(Falloff * (FogHeight - ViewData.CameraPosition.y), -60.0f, 60.0f);
		ViewData.FogColor = glm::vec4(glm::max(Fog.Color, glm::vec3(0.0f)), std::min(Fog.MaxOpacity, 1.0f));
		ViewData.FogParams =
			glm::vec4(Fog.Density * std::exp(Exponent), Falloff, std::max(Fog.StartDistance, 0.0f), 0.0f);
		ViewData.FogGlow = ViewData.LightColor * std::max(Fog.SunGlow, 0.0f);
	}

	// ---- What there is to draw ----
	if (!GatherDraws(Scene, *CameraView, TargetDesc.height))
	{
		return false;
	}
	const FFrustum Frustum(ViewData.ViewProjection);
	for (FMeshDraw& Draw : Draws)
	{
		Draw.bVisible = Frustum.Intersects(Draw.Bounds, Draw.World);
	}
	FindHiddenDraws(*CameraView, ViewData.ViewProjection, TargetDesc.width, TargetDesc.height);

	// The atlas for the shadows of the other lights has a size that can be halved again and again.
	const uint32 LightShadowAtlasSize = std::bit_floor(std::min(2 * ShadowMapSize, MaxLightShadowAtlasSize));
	bool bNewLightResources = false;
	if (!LocalLighting->Prepare(Scene, *CameraView, Aspect, Occlusion, LightShadowAtlasSize, bNewLightResources))
	{
		return false;
	}
	if (bNewLightResources)
	{
		RebuildBindingSets(BoundEnvironment);
	}
	ViewData.LocalLightParams = LocalLighting->GetViewParams();
	bool bHasLocalLight = false;
	Registry.ForEach<FPointLightComponent>([&](FEntity, const FPointLightComponent&) { bHasLocalLight = true; });
	Registry.ForEach<FSpotLightComponent>([&](FEntity, const FSpotLightComponent&) { bHasLocalLight = true; });
	if (ViewOverride != nullptr && ViewOverride->bWorkLight && !bFoundLight && ActiveEnvironment == nullptr &&
		!bHasLocalLight)
	{
		constexpr glm::vec3 WorkLightTravel(0.4f, -0.5f, -1.0f);
		constexpr float WorkLightIntensity = 2.0f;
		ViewData.LightDirection = glm::vec4(glm::normalize(glm::mat3(CameraToWorld) * WorkLightTravel), 0.0f);
		ViewData.LightColor = glm::vec4(glm::vec3(WorkLightIntensity), 1.0f);
	}

	std::vector<uint32> Solid;
	std::vector<std::pair<float, uint32>> BlendedByDepth;
	for (const uint32 Index : DrawOrder)
	{
		const FMeshDraw& Draw = Draws[Index];
		if (!Draw.bVisible)
		{
			continue;
		}
		if (!Draw.IsBlended())
		{
			Solid.push_back(Index);
			continue;
		}
		// How far in front of the camera the mesh's middle is. Sorting needs comparable numbers, whatever a game did to
		// its transforms.
		const float Depth = -(View * Draw.World * glm::vec4(Draw.Bounds.GetCenter(), 1.0f)).z;
		BlendedByDepth.emplace_back(std::isfinite(Depth) ? Depth : 0.0f, Index);
	}
	// The farthest first, so that each mixes with what is behind it.
	std::sort(BlendedByDepth.begin(),
			  BlendedByDepth.end(),
			  [](const std::pair<float, uint32>& A, const std::pair<float, uint32>& B)
			  { return A.first != B.first ? A.first > B.first : A.second < B.second; });
	std::vector<uint32> Blended;
	for (const std::pair<float, uint32>& Draw : BlendedByDepth)
	{
		Blended.push_back(Draw.second);
	}

	if (!PrepareParticles(Scene, Frustum, CameraToWorld))
	{
		return false;
	}
	const std::span<const FParticleDraw> ParticleDraws =
		ParticleRenderer != nullptr ? std::span(ParticleRenderer->GetDraws()) : std::span<const FParticleDraw>();

	// Blended surfaces hide nothing, so they are not in the depth the occlusion is worked out from.
	const bool bUseAmbientOcclusion = DepthOnlyFramebuffer != nullptr && !Solid.empty();
	ViewData.ScreenParams = glm::vec4(1.0f / static_cast<float>(TargetDesc.width),
									  1.0f / static_cast<float>(TargetDesc.height),
									  bUseAmbientOcclusion ? 1.0f : 0.0f,
									  static_cast<float>(Time));

	// ---- Shadow maps ----
	FShadowCascades Shadows;
	const bool bUseCascades = bFoundLight && LightSettings.bCastShadows && ShadowMapSize > 0;
	std::vector<FShadowMesh> ShadowMeshes;
	if (bUseCascades || !LocalLighting->GetShadowFaces().empty())
	{
		ShadowMeshes.reserve(DrawOrder.size());
		for (const uint32 Index : DrawOrder)
		{
			const FMeshDraw& Draw = Draws[Index];
			ShadowMeshes.push_back({Draw.Bounds,
									Draw.World,
									Draw.Material->bCastShadows,
									Draw.bVisible && Draw.Material->bReceiveShadows});
		}
		LocalLighting->FindCasters(ShadowMeshes);
	}
	if (bUseCascades)
	{
		Shadows = FitShadowCascades(
			*CameraView, Aspect, LightTravel, LightSettings.ShadowDistance, ShadowMapSize, ShadowMeshes);
	}
	if (!Shadows.Cascades.empty())
	{
		ViewData.WorldToLight = Shadows.WorldToLight;
		for (size_t Index = 0; Index < Shadows.Cascades.size(); ++Index)
		{
			const FShadowCascade& Cascade = Shadows.Cascades[Index];
			ViewData.ShadowCascades[Index] = glm::vec4(Cascade.Center, 1.0f / Cascade.Width, Cascade.NearDepth);
			ViewData.ShadowRanges[static_cast<glm::length_t>(Index)] = Cascade.DepthRange;
		}
		const float AngleRadians = glm::radians(std::clamp(LightSettings.SourceAngleDegrees, 0.0f, 45.0f));
		ViewData.ShadowParams = glm::vec4(
			static_cast<float>(Shadows.Cascades.size()), LightSettings.ShadowBias, 1.5f, std::tan(AngleRadians));
		// Shadows end over the last tenth of their distance, unless they reach all there is.
		const float FadeStart = Shadows.bCoversAll ? std::numeric_limits<float>::max() : Shadows.Distance * 0.9f;
		ViewData.ShadowParams2 =
			glm::vec4(1.0f / static_cast<float>(ShadowMapSize), FadeStart, 10.0f / Shadows.Distance, 0.0f);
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

	const bool bDrawOverlay = ViewOverride != nullptr && !ViewOverride->Overlay.empty();
	if (bDrawOverlay && OverlayRenderer == nullptr)
	{
		OverlayRenderer = FOverlayRenderer::Create(Device);
		if (OverlayRenderer == nullptr)
		{
			return false;
		}
	}

	// ---- Batches, buffers and pipelines, made before recording so that a failure leaves nothing open ----
	std::array<std::vector<FMeshBatch>, MaxShadowCascades> ShadowBatches;
	std::vector<FFaceBatches> LightShadowBatches;
	std::vector<FMeshBatch> PrepassBatches;
	std::vector<FMeshBatch> ColorBatches;
	std::vector<FBlendedRun> BlendedRuns;
	std::vector<FMeshBatch> OutlineBatches;
	const auto AddShadowBatches =
		[this](std::span<const uint32> Casters, nvrhi::IFramebuffer* Map, std::vector<FMeshBatch>& OutBatches)
	{
		std::vector<uint32> Indices;
		Indices.reserve(Casters.size());
		std::transform(Casters.begin(),
					   Casters.end(),
					   std::back_inserter(Indices),
					   [this](uint32 Caster) { return DrawOrder[Caster]; });
		return AddBatches(EMeshPass::Shadow, Indices, Map, OutBatches);
	};
	for (size_t Index = 0; Index < Shadows.Cascades.size(); ++Index)
	{
		if (!AddShadowBatches(Shadows.Cascades[Index].Casters, ShadowFramebuffers[Index], ShadowBatches[Index]))
		{
			return false;
		}
	}
	for (const FShadowFace& Face : LocalLighting->GetShadowFaces())
	{
		if (Face.Size == 0 || Face.Casters.empty())
		{
			continue;
		}
		FFaceBatches& Batches = LightShadowBatches.emplace_back();
		Batches.Face = &Face;
		if (!AddShadowBatches(Face.Casters, LocalLighting->GetShadowFramebuffer(), Batches.Batches))
		{
			return false;
		}
	}
	if ((bUseAmbientOcclusion && !AddBatches(EMeshPass::Prepass, Solid, DepthOnlyFramebuffer, PrepassBatches)) ||
		!AddBatches(EMeshPass::Color, Solid, Framebuffer, ColorBatches))
	{
		return false;
	}
	for (size_t Mesh = 0, Particles = 0; Mesh < Blended.size() || Particles < ParticleDraws.size();)
	{
		FBlendedRun& Run = BlendedRuns.emplace_back();
		const size_t FirstMesh = Mesh;
		while (Mesh < Blended.size() &&
			   (Particles == ParticleDraws.size() || BlendedByDepth[Mesh].first >= ParticleDraws[Particles].Depth))
		{
			++Mesh;
		}
		Run.FirstParticles = static_cast<uint32>(Particles);
		while (Particles < ParticleDraws.size() &&
			   (Mesh == Blended.size() || ParticleDraws[Particles].Depth > BlendedByDepth[Mesh].first))
		{
			++Particles;
		}
		Run.NumParticles = static_cast<uint32>(Particles) - Run.FirstParticles;
		const std::span<const uint32> Indices = std::span(Blended).subspan(FirstMesh, Mesh - FirstMesh);
		if (!AddBatches(EMeshPass::Color, Indices, Framebuffer, Run.Meshes))
		{
			return false;
		}
	}
	if (bDrawOutline)
	{
		const std::unordered_set<FEntity> Outlined(ViewOverride->Outlined.begin(), ViewOverride->Outlined.end());
		std::vector<uint32> OutlinedDraws;
		// Also where others hide them.
		std::copy_if(DrawOrder.begin(),
					 DrawOrder.end(),
					 std::back_inserter(OutlinedDraws),
					 [&](uint32 Index)
					 {
						 const FMeshDraw& Draw = Draws[Index];
						 return (Draw.bVisible || Draw.bHidden) && Outlined.contains(Draw.Entity);
					 });
		if (!AddBatches(EMeshPass::OutlineMask, OutlinedDraws, OutlineMaskFramebuffer, OutlineBatches))
		{
			return false;
		}
	}
	if (!EnsureObjectBuffers())
	{
		return false;
	}

	Stats = FRenderStats{};
	Stats.NumMeshes = static_cast<uint32>(Draws.size());
	Stats.NumVisibleMeshes = static_cast<uint32>(Solid.size() + Blended.size());
	Stats.NumHiddenMeshes = static_cast<uint32>(
		std::count_if(Draws.begin(), Draws.end(), [](const FMeshDraw& Draw) { return Draw.bHidden; }));
	Stats.NumShadowCascades = static_cast<uint32>(Shadows.Cascades.size());
	Stats.NumLocalLights = LocalLighting->GetNumLights();
	Stats.NumLightShadowFaces = static_cast<uint32>(LightShadowBatches.size());
	for (const FParticleDraw& Particles : ParticleDraws)
	{
		Stats.NumParticleSystems += Particles.bRibbon ? 0u : 1u;
		Stats.NumParticles += Particles.bRibbon ? 0u : Particles.Num;
		Stats.NumTrailPieces += Particles.bRibbon ? Particles.Num : 0u;
	}
	const auto CountBatches = [this](const std::vector<FMeshBatch>& Batches)
	{
		Stats.NumDrawCalls += static_cast<uint32>(Batches.size());
		for (const FMeshBatch& Batch : Batches)
		{
			const uint32 NumIndices = Batch.Mesh->Levels[Batch.Level].NumIndices;
			Stats.NumTriangles += static_cast<uint64>(NumIndices / 3) * Batch.NumInstances;
		}
	};
	std::for_each(ShadowBatches.begin(), ShadowBatches.end(), CountBatches);
	for (const FFaceBatches& Face : LightShadowBatches)
	{
		CountBatches(Face.Batches);
	}
	CountBatches(PrepassBatches);
	CountBatches(ColorBatches);
	for (const FBlendedRun& Run : BlendedRuns)
	{
		CountBatches(Run.Meshes);
	}
	CountBatches(OutlineBatches);

	// ---- Record ----
	CommandList->open();
	CommandList->writeBuffer(ViewConstants, &ViewData, sizeof(ViewData));
	UploadObjects();
	LocalLighting->Upload(*CommandList);
	Skinner->Dispatch(*CommandList);
	if (ParticleRenderer != nullptr)
	{
		ParticleRenderer->Upload(*CommandList);
	}
	ClearColorTexture(*CommandList,
					  HdrTexture,
					  nvrhi::Color(Camera.ClearColor.r, Camera.ClearColor.g, Camera.ClearColor.b, Camera.ClearColor.a));
	ClearDepthTexture(*CommandList, DepthTexture);

	for (size_t Index = 0; Index < Shadows.Cascades.size(); ++Index)
	{
		const nvrhi::TextureSubresourceSet Layer(0, 1, static_cast<uint32>(Index), 1);
		ClearDepthTexture(*CommandList, ShadowMap, 1.0f, Layer);
		nvrhi::GraphicsState ShadowState;
		ShadowState.framebuffer = ShadowFramebuffers[Index];
		ShadowState.viewport.addViewportAndScissorRect(
			nvrhi::Viewport(static_cast<float>(ShadowMapSize), static_cast<float>(ShadowMapSize)));
		const glm::mat4 ViewProjection = Shadows.GetViewProjection(Shadows.Cascades[Index]);
		DrawBatches(ShadowState, ShadowBatches[Index], &ViewProjection);
	}
	for (const FFaceBatches& Face : LightShadowBatches)
	{
		const glm::vec2 From(Face.Face->Corner);
		const glm::vec2 To(Face.Face->Corner + Face.Face->Size);
		nvrhi::GraphicsState ShadowState;
		ShadowState.framebuffer = LocalLighting->GetShadowFramebuffer();
		ShadowState.viewport.addViewportAndScissorRect(nvrhi::Viewport(From.x, To.x, From.y, To.y, 0.0f, 1.0f));
		DrawBatches(ShadowState, Face.Batches, &Face.Face->ViewProjection);
	}

	if (bUseAmbientOcclusion)
	{
		// Depth pre-pass: fills the depth buffer so the occlusion passes can read it before any shading happens.
		nvrhi::GraphicsState PrepassState;
		PrepassState.framebuffer = DepthOnlyFramebuffer;
		PrepassState.viewport.addViewportAndScissorRect(
			nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));
		DrawBatches(PrepassState, PrepassBatches);
		ResolveDepth();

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
		nvrhi::DrawArguments SkyArgs;
		SkyArgs.vertexCount = 3;
		CommandList->draw(SkyArgs);
	}

	DrawBatches(State, ColorBatches);
	for (const FBlendedRun& Run : BlendedRuns)
	{
		DrawBatches(State, Run.Meshes);
		if (Run.NumParticles > 0)
		{
			ParticleRenderer->Draw(*CommandList, *ViewBindingSet, Run.FirstParticles, Run.NumParticles);
		}
	}
	if (!bUseAmbientOcclusion)
	{
		ResolveDepth();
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
	const bool bSRGBTarget = nvrhi::getFormatInfo(TargetDesc.format).isSRGB;
	TonemapData.bEncodeSRGB = Tonemap.Mode != ETonemapper::Linear && !bSRGBTarget ? 1u : 0u;
	TonemapData.NumSamples = NumSamples;
	CommandList->setPushConstants(&TonemapData, sizeof(TonemapData));
	nvrhi::DrawArguments FullscreenArgs;
	FullscreenArgs.vertexCount = 3;
	CommandList->draw(FullscreenArgs);

	if (bDrawOverlay)
	{
		OverlayRenderer->Draw(*CommandList,
							  *ColorTarget,
							  *SceneDepth,
							  ViewData.ViewProjection,
							  ViewOverride->Overlay,
							  ViewOverride->OverlayColor);
	}
	if (bDrawOutline)
	{
		DrawOutline(*ViewOverride,
					OutlineBatches,
					ViewData.ViewProjection,
					TargetFramebuffer,
					OutlineGraphicsPipeline,
					bSRGBTarget);
	}
	DrawWidgets(Scene, *ColorTarget, SceneDepth, ViewOverride);

	CommandList->close();
	NvDevice->executeCommandList(CommandList);
	return true;
}

void FRenderer::DrawWidgets(const FScene& Scene,
							nvrhi::ITexture& ColorTarget,
							nvrhi::ITexture* Depth,
							const FRenderView* View)
{
	FWidgetFrames Frames;
	FWidgetTarget Target{ColorTarget, Depth, View};
	if (View != nullptr)
	{
		Target.Icons = View->Icons;
		Target.bDrawWidgets = View->bDrawWidgets;
		Frames.Entities = View->Outlined;
		Frames.Color = View->OutlineColor;
		Frames.Width = View->OutlineWidth;
	}
	WidgetRenderer->Draw(*CommandList, Scene, Target, Textures, Frames);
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
	if (PickFramebuffer)
	{
		return true;
	}
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	PickPixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Pick_frag_spv, sizeof(Pick_frag_spv));
	if (!PickPixelShader)
	{
		PP_LOG(Renderer, Error, "Failed to create the picking shader");
		return false;
	}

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
	if (PickTarget && PickDepth)
	{
		PickFramebuffer = NvDevice->createFramebuffer(
			nvrhi::FramebufferDesc().addColorAttachment(PickTarget).setDepthAttachment(PickDepth));
	}
	if (!PickFramebuffer)
	{
		PP_LOG(Renderer, Error, "Failed to create the picking resources");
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
	FEntity Widget;
	float WidgetDepth = 0.0f;
	if (View.bDrawWidgets)
	{
		const std::vector<FWidgetRect> Layout = LayoutWidgets(Scene, glm::vec2(ViewSize), &View);
		Widget = FindWidgetAt(Scene, Layout, Pixel);
		const auto Rect = std::find_if(
			Layout.begin(), Layout.end(), [Widget](const FWidgetRect& Other) { return Other.Entity == Widget; });
		WidgetDepth = Rect != Layout.end() ? Rect->Depth : 0.0f;
		if (!Widget.IsNull() && WidgetDepth <= 0.0f)
		{
			return Widget;
		}
	}
	// The nearest icon there, which is the last.
	const std::vector<FViewIconRect> Icons = LayoutIcons(View.Icons, glm::vec2(ViewSize), View);
	const auto Icon = std::find_if(
		Icons.rbegin(), Icons.rend(), [Pixel](const FViewIconRect& Other) { return Other.Rect.Contains(Pixel); });
	if (!EnsurePickResources())
	{
		return NullEntity;
	}

	const float Aspect = static_cast<float>(ViewSize.x) / static_cast<float>(ViewSize.y);
	const glm::mat4 ViewProjection = MakePickMatrix(ViewSize, glm::uvec2(Pixel)) * View.GetViewProjectionMatrix(Aspect);

	// The same culling and depth test as the colour pass: only what is visible can be picked.
	bool bComplete = GatherDraws(Scene, View, ViewSize.y);
	const FFrustum Frustum(ViewProjection);
	std::vector<uint32> Solid;
	std::vector<uint32> Visible;
	for (const uint32 Index : DrawOrder)
	{
		if (Frustum.Intersects(Draws[Index].Bounds, Draws[Index].World))
		{
			Visible.push_back(Index);
			if (!Draws[Index].IsBlended())
			{
				Solid.push_back(Index);
			}
		}
	}
	std::vector<FMeshBatch> SolidBatches;
	std::vector<FMeshBatch> Batches;
	bComplete = bComplete && AddBatches(EMeshPass::Pick, Solid, PickFramebuffer, SolidBatches) &&
				AddBatches(EMeshPass::Pick, Visible, PickFramebuffer, Batches) && EnsureObjectBuffers();
	if (!bComplete)
	{
		return NullEntity;
	}

	CommandList->open();
	UploadObjects();
	Skinner->Dispatch(*CommandList);
	CommandList->close();
	Device.GetDevice()->executeCommandList(CommandList);

	// What the shaders of materials may ask for where it says how solid they are.
	FViewConstants ViewData{};
	ViewData.ViewProjection = View.GetViewProjectionMatrix(Aspect);
	ViewData.InverseViewProjection = glm::inverse(ViewData.ViewProjection);
	ViewData.CameraPosition = glm::vec4(glm::vec3(View.CameraToWorld[3]), 1.0f);
	ViewData.ScreenParams.w = static_cast<float>(Time);
	// The entity of the nearest mesh at the pixel, of those nearer than a depth.
	const auto FindMesh = [&](float Depth, bool bWithBlended)
	{
		CommandList->open();
		CommandList->writeBuffer(ViewConstants, &ViewData, sizeof(ViewData));
		CommandList->clearTextureUInt(PickTarget, nvrhi::AllSubresources, 0);
		ClearDepthTexture(*CommandList, PickDepth, Depth);
		nvrhi::GraphicsState State;
		State.framebuffer = PickFramebuffer;
		State.viewport.addViewportAndScissorRect(nvrhi::Viewport(1.0f, 1.0f));
		DrawBatches(State, bWithBlended ? Batches : SolidBatches, &ViewProjection);
		CommandList->close();
		Device.GetDevice()->executeCommandList(CommandList);

		std::vector<uint8> Pixels;
		uint32 Id = 0;
		if (!Device.ReadbackTexture(PickTarget, Pixels) || Pixels.size() < sizeof(Id))
		{
			return NullEntity;
		}
		std::memcpy(&Id, Pixels.data(), sizeof(Id));
		const auto Found =
			std::find_if(Draws.begin(), Draws.end(), [Id](const FMeshDraw& Draw) { return Draw.Object == Id - 1; });
		return Id == 0 || Found == Draws.end() ? NullEntity : Found->Entity;
	};
	// Widgets are drawn over blended surfaces, which leave no depth to hide them with.
	if (!Widget.IsNull() && FindMesh(WidgetDepth, false).IsNull())
	{
		return Widget;
	}
	if (Icon != Icons.rend() && FindMesh(Icon->Rect.Depth, false).IsNull())
	{
		return Icon->Rect.Entity;
	}
	return FindMesh(1.0f, true);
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
			AddTransformedBounds(Skinner->GetPosedBounds(Scene, Entity, MeshRenderer->MeshId)
									 .value_or(Meshes[MeshRenderer->MeshId].Bounds),
								 Scene.GetWorldMatrix(Entity),
								 Min,
								 Max);
			bAny = true;
		}
		const FLandscapeComponent* Component =
			Registry.IsValid(Entity) ? Registry.FindComponent<FLandscapeComponent>(Entity) : nullptr;
		if (const std::shared_ptr<const FLandscape> Landscape =
				Component != nullptr ? Landscapes.Find(Component->LandscapeId) : nullptr)
		{
			AddTransformedBounds(Landscape->GetBounds(), Scene.GetWorldMatrix(Entity), Min, Max);
			bAny = true;
		}
	}
	if (!bAny)
	{
		return std::nullopt;
	}
	return FBounds{Min, Max};
}

std::optional<FSurfaceHit> FRenderer::Raycast(const FScene& Scene,
											  const glm::vec3& Origin,
											  const glm::vec3& Direction,
											  float MaxDistance,
											  std::span<const FEntity> Ignored) const
{
	const glm::vec3 Unit = glm::normalize(Direction);
	const std::unordered_set<FEntity> LeftOut(Ignored.begin(), Ignored.end());
	std::optional<FSurfaceHit> Closest;
	Scene.GetRegistry().ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent& MeshRenderer)
		{
			if (!IsValidMesh(MeshRenderer.MeshId) || LeftOut.contains(Entity))
			{
				return;
			}
			const FGpuMaterial* const Graph = Materials->Find(MeshRenderer.MaterialId);
			const bool bDoubleSided =
				Graph != nullptr && Graph->Source != nullptr ? Graph->Source->bTwoSided : MeshRenderer.bDoubleSided;
			// Distances along the ray are the same in the mesh's space, where its direction is scaled along.
			const FGpuMesh& Mesh = Meshes[MeshRenderer.MeshId];
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			const glm::mat4 ToMesh = glm::affineInverse(World);
			const std::optional<FMeshRayHit> Hit = RaycastMesh(Mesh.Geometry,
															   Mesh.Bounds,
															   glm::vec3(ToMesh * glm::vec4(Origin, 1.0f)),
															   glm::vec3(ToMesh * glm::vec4(Unit, 0.0f)),
															   Closest ? Closest->Distance : MaxDistance,
															   bDoubleSided);
			if (Hit)
			{
				const glm::vec3 Normal = glm::transpose(glm::mat3(ToMesh)) * Hit->Normal;
				Closest = FSurfaceHit{Entity, Origin + Unit * Hit->Distance, glm::normalize(Normal), Hit->Distance};
			}
		});
	Scene.GetRegistry().ForEach<FLandscapeComponent>(
		[&](FEntity Entity, const FLandscapeComponent& Component)
		{
			const std::shared_ptr<const FLandscape> Landscape = Landscapes.Find(Component.LandscapeId);
			if (Landscape == nullptr || LeftOut.contains(Entity))
			{
				return;
			}
			const glm::mat4 ToGround = glm::affineInverse(Scene.GetWorldMatrix(Entity));
			const glm::vec3 Along(ToGround * glm::vec4(Unit, 0.0f));
			const std::optional<FLandscapeHit> Hit = Landscape->Raycast(
				glm::vec3(ToGround * glm::vec4(Origin, 1.0f)), Along, Closest ? Closest->Distance : MaxDistance);
			if (Hit)
			{
				const glm::vec3 Normal = glm::transpose(glm::mat3(ToGround)) * Hit->Normal;
				Closest = FSurfaceHit{Entity, Origin + Unit * Hit->Distance, glm::normalize(Normal), Hit->Distance};
			}
		});
	return Closest;
}

bool FRenderer::EnsureOutlineResources(uint32 Width, uint32 Height)
{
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
	if (!OutlineMaskFramebuffer || !OutlineBindingSet)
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

void FRenderer::DrawOutline(const FRenderView& View,
							const std::vector<FMeshBatch>& Batches,
							const glm::mat4& ViewProjection,
							nvrhi::IFramebuffer* TargetFramebuffer,
							nvrhi::IGraphicsPipeline* Pipeline,
							bool bSRGBTarget)
{
	const nvrhi::Viewport Viewport(static_cast<float>(OutlineMask->getDesc().width),
								   static_cast<float>(OutlineMask->getDesc().height));
	ClearColorTexture(*CommandList, OutlineMask, nvrhi::Color(0.0f));
	nvrhi::GraphicsState MaskState;
	MaskState.framebuffer = OutlineMaskFramebuffer;
	MaskState.viewport.addViewportAndScissorRect(Viewport);
	DrawBatches(MaskState, Batches, &ViewProjection);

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
