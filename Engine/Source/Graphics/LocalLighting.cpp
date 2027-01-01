#include "Graphics/LocalLighting.h"

#include "Core/Log.h"
#include "Core/Scene.h"
#include "Graphics/BufferCapacity.h"
#include "Graphics/ClearTexture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <span>

namespace
{
/** What the shaders read of a light. Must match FLocalLight in LocalLights.glsl (std430). */
struct FLocalLightData
{
	glm::vec3 Position;
	float InverseRadius;
	glm::vec3 Color;
	float SourceRadius;
	glm::vec3 Right;
	float ConeScale;
	glm::vec3 Up;
	float ConeOffset;
	float ShadowScale;
	float ShadowLimit;
	float InverseNear;
	float InverseDepthRange;
	float ShadowBias;
	uint32 IsSpot;
	glm::vec2 Faces[6];
	uint32 Padding[2];
};
static_assert(sizeof(FLocalLightData) == 144, "FLocalLightData must match the std430 layout in the shaders");

constexpr uint32 NumClusters = FLightClusters::CountX * FLightClusters::CountY * FLightClusters::CountZ;
/** Lights beyond that, in one image, are left out. */
constexpr uint32 MaxLights = 1u << 16;

// Binding slots in set 0 of the mesh shader.
constexpr uint32 LightSlot = 5;
constexpr uint32 ClusterSlot = 6;
constexpr uint32 ClusterLightSlot = 7;
constexpr uint32 ShadowSlot = 8;

FLocalLightData MakeLightData(const FLocalLight& Light, std::span<const FShadowFace> Faces, uint32 AtlasSize)
{
	FLocalLightData Data{};
	Data.Position = Light.Position;
	Data.InverseRadius = 1.0f / Light.Radius;
	Data.Color = Light.Color;
	Data.SourceRadius = Light.SourceRadius;
	Data.Right = Light.Axes[0];
	Data.Up = Light.Axes[1];
	Data.ShadowBias = Light.ShadowBias;
	Data.IsSpot = Light.bSpot ? 1u : 0u;
	if (Light.bSpot)
	{
		const float CosOuter = std::cos(Light.OuterAngle);
		Data.ConeScale = 1.0f / std::max(std::cos(Light.InnerAngle) - CosOuter, 1e-5f);
		Data.ConeOffset = -CosOuter * Data.ConeScale;
	}
	std::fill(std::begin(Data.Faces), std::end(Data.Faces), glm::vec2(-1.0f));
	const float InverseAtlasSize = 1.0f / static_cast<float>(std::max(AtlasSize, 1u));
	for (size_t Index = 0; Index < Faces.size(); ++Index)
	{
		const FShadowFace& Face = Faces[Index];
		if (Face.Size == 0)
		{
			continue;
		}
		// All faces of a light that are drawn are alike but for where they are.
		const float HalfWidth = 0.5f * static_cast<float>(Face.Size);
		Data.Faces[Index] = (glm::vec2(Face.Corner) + HalfWidth) * InverseAtlasSize;
		Data.ShadowScale = HalfWidth * InverseAtlasSize / Face.TanHalfAngle;
		Data.ShadowLimit = Face.TanHalfAngle * (HalfWidth - static_cast<float>(FShadowFace::Margin)) / HalfWidth;
		Data.InverseNear = 1.0f / Face.Near;
		Data.InverseDepthRange = 1.0f / Face.Near - 1.0f / Face.Far;
	}
	return Data;
}
} // namespace

FLocalLighting::FLocalLighting(FRenderDevice& InDevice) : Device(InDevice) {}

std::unique_ptr<FLocalLighting> FLocalLighting::Create(FRenderDevice& Device)
{
	std::unique_ptr<FLocalLighting> Lighting(new FLocalLighting(Device));
	// The shaders always need something bound.
	bool bNewResources = false;
	if (!Lighting->CreateShadowAtlas(1) || !Lighting->EnsureBuffers(bNewResources))
	{
		return nullptr;
	}
	return Lighting;
}

void FLocalLighting::AddToLayout(nvrhi::BindingLayoutDesc& Layout)
{
	Layout.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(LightSlot));
	Layout.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(ClusterSlot));
	Layout.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(ClusterLightSlot));
	Layout.addItem(nvrhi::BindingLayoutItem::Texture_SRV(ShadowSlot));
}

void FLocalLighting::AddToSet(nvrhi::BindingSetDesc& Set) const
{
	Set.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(LightSlot, LightBuffer));
	Set.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(ClusterSlot, ClusterBuffer));
	Set.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(ClusterLightSlot, ClusterLightBuffer));
	Set.addItem(nvrhi::BindingSetItem::Texture_SRV(ShadowSlot, ShadowAtlas));
}

bool FLocalLighting::CreateShadowAtlas(uint32 Size)
{
	nvrhi::TextureDesc Desc;
	Desc.width = Size;
	Desc.height = Size;
	Desc.format = nvrhi::Format::D32;
	Desc.debugName = "Light Shadow Atlas";
	Desc.isRenderTarget = true;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Desc.setClearValue(nvrhi::Color(1.0f));
	Desc.useClearValue = true;
	const nvrhi::TextureHandle Texture = Device.GetDevice()->createTexture(Desc);
	const nvrhi::FramebufferHandle Framebuffer =
		Texture ? Device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(Texture)) : nullptr;
	if (!Framebuffer)
	{
		PP_LOG(Renderer, Error, "Failed to create the %u x %u shadow atlas for lights", Size, Size);
		return false;
	}
	ShadowAtlas = Texture;
	ShadowFramebuffer = Framebuffer;
	return true;
}

bool FLocalLighting::EnsureBuffer(
	nvrhi::BufferHandle& Buffer, size_t NumNeeded, uint32 Max, uint32 Stride, const char* DebugName)
{
	if (Buffer && Buffer->getDesc().byteSize >= NumNeeded * Stride)
	{
		return true;
	}
	nvrhi::BufferDesc Desc;
	Desc.byteSize = static_cast<uint64>(GetBufferCapacity(static_cast<uint32>(NumNeeded), Max)) * Stride;
	Desc.structStride = Stride;
	Desc.debugName = DebugName;
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Buffer = Device.GetDevice()->createBuffer(Desc);
	if (!Buffer)
	{
		PP_LOG(Renderer, Error, "Failed to create the buffer '%s'", DebugName);
	}
	return Buffer != nullptr;
}

bool FLocalLighting::EnsureBuffers(bool& bOutNewResources)
{
	const std::array<nvrhi::IBuffer*, 3> Before = {LightBuffer, ClusterBuffer, ClusterLightBuffer};
	const bool bEnsured =
		EnsureBuffer(LightBuffer, Lights.size(), MaxLights, sizeof(FLocalLightData), "Lights") &&
		EnsureBuffer(ClusterBuffer, NumClusters, NumClusters, sizeof(glm::uvec2), "Light Clusters") &&
		EnsureBuffer(
			ClusterLightBuffer, Clusters.Lights.size(), FLightClusters::MaxEntries, sizeof(uint32), "Cluster Lights");
	bOutNewResources |= Before != std::array<nvrhi::IBuffer*, 3>{LightBuffer, ClusterBuffer, ClusterLightBuffer};
	return bEnsured;
}

bool FLocalLighting::Prepare(const FScene& Scene,
							 const FCameraView& View,
							 float AspectRatio,
							 const FOcclusionBuffer& Occlusion,
							 uint32 AtlasSize,
							 bool& bOutNewResources)
{
	Lights = GatherLocalLights(Scene, FFrustum(View.GetViewProjectionMatrix(AspectRatio)), Occlusion);
	const bool bTooMany = Lights.size() > MaxLights;
	Lights.resize(std::min<size_t>(Lights.size(), MaxLights));
	Clusters = MakeLightClusters(View, AspectRatio, Lights);
	if ((bTooMany || !Clusters.bComplete) && !bLoggedTooManyLights)
	{
		bLoggedTooManyLights = true;
		PP_LOG(Renderer,
			   Warning,
			   "Too many point and spot lights shine on the same places: some are not drawn. A smaller "
			   "AttenuationRadius helps");
	}

	Shadows = FLightShadows{};
	const bool bCastShadows =
		AtlasSize > 0 &&
		std::any_of(Lights.begin(), Lights.end(), [](const FLocalLight& Light) { return Light.bCastShadows; });
	if (bCastShadows)
	{
		if (ShadowAtlas->getDesc().width != AtlasSize)
		{
			if (!CreateShadowAtlas(AtlasSize))
			{
				return false;
			}
			bOutNewResources = true;
		}
		Shadows = FitLightShadows(View, AspectRatio, Lights, AtlasSize);
		if (Shadows.NumWithoutRoom > 0 && !bLoggedNoRoom)
		{
			bLoggedNoRoom = true;
			PP_LOG(
				Renderer,
				Warning,
				"There is no room for the shadows of %u lights: the smallest in the image have none. Turn CastShadows "
				"off where they do not matter",
				Shadows.NumWithoutRoom);
		}
	}
	return EnsureBuffers(bOutNewResources);
}

void FLocalLighting::Upload(nvrhi::ICommandList& CommandList) const
{
	if (Lights.empty())
	{
		return;
	}
	std::vector<FLocalLightData> Data;
	Data.reserve(Lights.size());
	for (size_t Index = 0; Index < Lights.size(); ++Index)
	{
		std::span<const FShadowFace> Faces;
		if (!Shadows.FirstFaces.empty() && Shadows.FirstFaces[Index] != FLightShadows::NoFaces)
		{
			Faces = std::span(Shadows.Faces).subspan(Shadows.FirstFaces[Index], GetNumShadowFaces(Lights[Index]));
		}
		Data.push_back(MakeLightData(Lights[Index], Faces, ShadowAtlas->getDesc().width));
	}
	CommandList.writeBuffer(LightBuffer, Data.data(), Data.size() * sizeof(FLocalLightData));
	CommandList.writeBuffer(ClusterBuffer, Clusters.Clusters.data(), Clusters.Clusters.size() * sizeof(glm::uvec2));
	if (!Clusters.Lights.empty())
	{
		CommandList.writeBuffer(ClusterLightBuffer, Clusters.Lights.data(), Clusters.Lights.size() * sizeof(uint32));
	}
	if (!Shadows.Faces.empty())
	{
		ClearDepthTexture(CommandList, ShadowAtlas);
	}
}

glm::vec4 FLocalLighting::GetViewParams() const
{
	return glm::vec4(Clusters.SliceScale,
					 Clusters.SliceOffset,
					 Lights.empty() ? 0.0f : 1.0f,
					 1.0f / static_cast<float>(ShadowAtlas->getDesc().width));
}
