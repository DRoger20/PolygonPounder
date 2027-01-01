#include "Graphics/ParticleRenderer.h"

#include "Core/Log.h"
#include "Core/Particles.h"
#include "Graphics/BindingConventions.h"
#include "Graphics/BufferCapacity.h"

#include "ParticleMultisampled_frag.spv.h"
#include "Particle_frag.spv.h"
#include "Particle_vert.spv.h"
#include "Ribbon_vert.spv.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

namespace
{
// Must match the FParticles push constant block in Particle.vert, Ribbon.vert and Particle.glsl.
struct FParticleConstants
{
	glm::vec4 Right{0.0f};
	glm::vec4 Up{0.0f};
	int32 NumSamples = 1;
	int32 bFlat = 0;
	int32 bSoft = 0;
	int32 Padding = 0;
};
static_assert(sizeof(FParticleConstants) == 48, "FParticleConstants must match the push constant block");

/** In one image: 64 MB of them. */
constexpr uint32 MaxInstances = 1u << 20;
/** The pieces of ribbons in one image: 96 MB. */
constexpr uint32 MaxRibbons = 1u << 20;
} // namespace

FParticleRenderer::FParticleRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

std::unique_ptr<FParticleRenderer>
FParticleRenderer::Create(FRenderDevice& Device, nvrhi::BindingLayoutHandle ViewLayout, nvrhi::TextureHandle Dot)
{
	std::unique_ptr<FParticleRenderer> Renderer(new FParticleRenderer(Device));
	Renderer->ViewLayout = std::move(ViewLayout);
	Renderer->Dot = std::move(Dot);
	if (!Renderer->Initialize())
	{
		PP_LOG(Renderer, Error, "Failed to create the resources for particles");
		return nullptr;
	}
	return Renderer;
}

bool FParticleRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	VertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Particle_vert_spv, sizeof(Particle_vert_spv));
	RibbonVertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Ribbon_vert_spv, sizeof(Ribbon_vert_spv));
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Particle_frag_spv, sizeof(Particle_frag_spv));
	MultisampledPixelShader = Device.CreateShader(
		nvrhi::ShaderType::Pixel, ParticleMultisampled_frag_spv, sizeof(ParticleMultisampled_frag_spv));
	if (!VertexShader || !RibbonVertexShader || !PixelShader || !MultisampledPixelShader)
	{
		return false;
	}
	const auto MakeAttribute = [](const char* Name, size_t Offset, size_t Stride = sizeof(FInstance))
	{
		return nvrhi::VertexAttributeDesc()
			.setName(Name)
			.setFormat(nvrhi::Format::RGBA32_FLOAT)
			.setOffset(static_cast<uint32>(Offset))
			.setElementStride(static_cast<uint32>(Stride))
			.setIsInstanced(true);
	};
	const nvrhi::VertexAttributeDesc Attributes[] = {
		MakeAttribute("POSITION", offsetof(FInstance, Place)),
		MakeAttribute("COLOR", offsetof(FInstance, Color)),
		MakeAttribute("STRETCH", offsetof(FInstance, Stretch)),
		MakeAttribute("TEXCOORD", offsetof(FInstance, UV)),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, static_cast<uint32>(std::size(Attributes)), VertexShader);

	constexpr size_t Stride = sizeof(FRibbonInstance);
	const nvrhi::VertexAttributeDesc RibbonAttributes[] = {
		MakeAttribute("POSITION0", offsetof(FRibbonInstance, Places), Stride),
		MakeAttribute("POSITION1", offsetof(FRibbonInstance, Places) + sizeof(glm::vec4), Stride),
		MakeAttribute("COLOR0", offsetof(FRibbonInstance, Colors), Stride),
		MakeAttribute("COLOR1", offsetof(FRibbonInstance, Colors) + sizeof(glm::vec4), Stride),
		MakeAttribute("ACROSS0", offsetof(FRibbonInstance, Across), Stride),
		MakeAttribute("ACROSS1", offsetof(FRibbonInstance, Across) + sizeof(glm::vec4), Stride),
	};
	RibbonInputLayout = NvDevice->createInputLayout(
		RibbonAttributes, static_cast<uint32>(std::size(RibbonAttributes)), RibbonVertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.setRegisterSpaceAndDescriptorSet(1);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FParticleConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	Sampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
	RepeatSampler = NvDevice->createSampler(nvrhi::SamplerDesc()
												.setAllFilters(true)
												.setAddressU(nvrhi::SamplerAddressMode::Clamp)
												.setAddressV(nvrhi::SamplerAddressMode::Repeat));
	return InputLayout && RibbonInputLayout && BindingLayout && Sampler && RepeatSampler && ViewLayout && Dot;
}

bool FParticleRenderer::PrepareTarget(const FParticleTarget& Target)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	if (Depth.Get() != &Target.Depth)
	{
		Depth = &Target.Depth;
		BindingSets.clear();
		RepeatBindingSets.clear();
	}
	Framebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(&Target.Color));
	if (!Framebuffer)
	{
		return false;
	}
	const uint32 NumSamples = Target.Color.getDesc().sampleCount;
	FPipelines& Found = Pipelines[NumSamples];
	if (!Found.Particles || !Found.Ribbons)
	{
		Found.Particles = CreatePipeline(false, NumSamples);
		Found.Ribbons = CreatePipeline(true, NumSamples);
	}
	Pipeline = &Found;
	return Found.Particles && Found.Ribbons;
}

nvrhi::GraphicsPipelineHandle FParticleRenderer::CreatePipeline(bool bRibbon, uint32 NumSamples)
{
	nvrhi::GraphicsPipelineDesc Desc;
	Desc.inputLayout = bRibbon ? RibbonInputLayout : InputLayout;
	Desc.VS = bRibbon ? RibbonVertexShader : VertexShader;
	Desc.PS = NumSamples > 1 ? MultisampledPixelShader : PixelShader;
	Desc.primType = nvrhi::PrimitiveType::TriangleList;
	Desc.bindingLayouts = {ViewLayout, BindingLayout};
	Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
	Desc.renderState.depthStencilState.depthTestEnable = false;
	Desc.renderState.depthStencilState.depthWriteEnable = false;
	// The colour is multiplied by alpha already, so that one with an alpha of 0 is added.
	nvrhi::BlendState::RenderTarget& Blend = Desc.renderState.blendState.targets[0];
	Blend.blendEnable = true;
	Blend.srcBlend = nvrhi::BlendFactor::One;
	Blend.destBlend = nvrhi::BlendFactor::InvSrcAlpha;
	Blend.srcBlendAlpha = nvrhi::BlendFactor::One;
	Blend.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
	nvrhi::GraphicsPipelineHandle Created =
		Device.GetDevice()->createGraphicsPipeline(Desc, Framebuffer->getFramebufferInfo());
	if (!Created)
	{
		PP_LOG(Renderer, Error, "Failed to create the pipeline for %s", bRibbon ? "trails" : "particles");
	}
	return Created;
}

nvrhi::IBindingSet*
FParticleRenderer::GetBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures, bool bRepeat)
{
	if (Id >= Textures.size())
	{
		Id = InvalidTextureId;
	}
	nvrhi::BindingSetHandle& BindingSet = bRepeat ? RepeatBindingSets[Id] : BindingSets[Id];
	if (!BindingSet)
	{
		nvrhi::BindingSetDesc Desc;
		Desc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FParticleConstants)));
		Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Depth));
		Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Id == InvalidTextureId ? Dot.Get() : Textures[Id].Get()));
		Desc.addItem(nvrhi::BindingSetItem::Sampler(0, bRepeat ? RepeatSampler : Sampler));
		BindingSet = Device.GetDevice()->createBindingSet(Desc, BindingLayout);
	}
	return BindingSet;
}

void FParticleRenderer::AddInstances(const FParticleSystemComponent& System, const glm::mat4& World)
{
	const glm::ivec2 Grid = GetParticleImageGrid(System);
	const glm::vec2 ImageSize = 1.0f / glm::vec2(Grid);
	const glm::vec3 CameraPosition(CameraToWorld[3]);
	const glm::vec3 Forward = -glm::normalize(glm::vec3(CameraToWorld[2]));
	Unsorted.clear();
	Order.clear();
	for (const FParticle& Particle : System.Particles)
	{
		const FParticleSprite Sprite = MakeParticleSprite(System, Particle, World);
		const float ParticleDepth = glm::dot(Sprite.Position - CameraPosition, Forward);
		// Sorting needs numbers, whatever a game did to its transforms.
		if (!(Sprite.Size > 0.0f) || !(Sprite.Color.a > 0.0f) || !std::isfinite(ParticleDepth))
		{
			continue;
		}
		Order.push_back({ParticleDepth, static_cast<uint32>(Unsorted.size())});
		FInstance& Instance = Unsorted.emplace_back();
		Instance.Place = glm::vec4(Sprite.Position, Sprite.Size);
		Instance.Color = glm::max(Sprite.Color, glm::vec4(0.0f));
		Instance.Stretch = glm::vec4(Sprite.Stretch, Sprite.Rotation);
		const glm::vec2 Corner = glm::vec2(Sprite.Image % Grid.x, Sprite.Image / Grid.x) * ImageSize;
		Instance.UV = glm::vec4(Corner, Corner + ImageSize);
	}
	if (System.Blend == EParticleBlend::Additive)
	{
		// Light adds up in any order.
		Instances.insert(Instances.end(), Unsorted.begin(), Unsorted.end());
		return;
	}
	std::sort(Order.begin(),
			  Order.end(),
			  [](const FSortedInstance& A, const FSortedInstance& B)
			  { return A.Depth != B.Depth ? A.Depth > B.Depth : A.Index < B.Index; });
	std::transform(Order.begin(),
				   Order.end(),
				   std::back_inserter(Instances),
				   [this](const FSortedInstance& Sorted) { return Unsorted[Sorted.Index]; });
}

void FParticleRenderer::AddRibbons(const FParticleDraw& Draw, const glm::mat4& View)
{
	FParticleDraw Added = Draw;
	Added.bRibbon = true;
	Added.First = static_cast<uint32>(Ribbons.size());
	// The way of the ribbon at a point: between those of the pieces on both sides, so that they meet there.
	const auto GetWay = [this](size_t Index)
	{
		const auto GetPiece = [this](size_t Older)
		{
			const glm::vec3 Piece = RibbonPoints[Older - 1].Position - RibbonPoints[Older].Position;
			const float Length = glm::length(Piece);
			return Length > 1e-6f ? Piece / Length : glm::vec3(0.0f);
		};
		glm::vec3 Way(0.0f);
		if (!RibbonPoints[Index].bBegins)
		{
			Way += GetPiece(Index);
		}
		if (Index + 1 < RibbonPoints.size() && !RibbonPoints[Index + 1].bBegins)
		{
			Way += GetPiece(Index + 1);
		}
		const float Length = glm::length(Way);
		return Length > 1e-6f ? Way / Length : glm::vec3(0.0f);
	};
	const auto GetAcross = [&](size_t Index)
	{
		const FRibbonPoint& Point = RibbonPoints[Index];
		return glm::vec4(Draw.bFlat ? Point.Side : GetWay(Index), Point.Along);
	};
	for (size_t Index = 1; Index < RibbonPoints.size(); ++Index)
	{
		const FRibbonPoint& Newer = RibbonPoints[Index - 1];
		const FRibbonPoint& Older = RibbonPoints[Index];
		const bool bSeen = (Newer.Width > 0.0f || Older.Width > 0.0f) && (Newer.Color.a > 0.0f || Older.Color.a > 0.0f);
		if (Older.bBegins || !bSeen || Newer.Position == Older.Position)
		{
			continue;
		}
		if (Ribbons.size() >= MaxRibbons)
		{
			break;
		}
		FRibbonInstance& Ribbon = Ribbons.emplace_back();
		Ribbon.Places[0] = glm::vec4(Newer.Position, Newer.Width);
		Ribbon.Places[1] = glm::vec4(Older.Position, Older.Width);
		Ribbon.Colors[0] = Newer.Color;
		Ribbon.Colors[1] = Older.Color;
		Ribbon.Across[0] = GetAcross(Index - 1);
		Ribbon.Across[1] = GetAcross(Index);
	}
	Added.Num = static_cast<uint32>(Ribbons.size()) - Added.First;
	if (Added.Num > 0)
	{
		const float Middle = -(View * glm::vec4(GetRibbonBounds(RibbonPoints).GetCenter(), 1.0f)).z;
		Added.Depth = std::isfinite(Middle) ? Middle : 0.0f;
		Draws.push_back(Added);
	}
}

bool FParticleRenderer::EnsureBuffer(nvrhi::BufferHandle& Buffer, size_t Num, size_t Stride, const char* Name)
{
	if (!Buffer || Buffer->getDesc().byteSize < Num * Stride)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetBufferCapacity(static_cast<uint32>(Num), MaxInstances) * Stride;
		Desc.isVertexBuffer = true;
		Desc.debugName = Name;
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		Buffer = Device.GetDevice()->createBuffer(Desc);
	}
	return Buffer != nullptr;
}

bool FParticleRenderer::Prepare(const FScene& Scene,
								const FFrustum& Frustum,
								const FOcclusionBuffer& Occlusion,
								const glm::mat4& InCameraToWorld,
								const FParticleTarget& Target,
								std::span<const nvrhi::TextureHandle> Textures)
{
	CameraToWorld = InCameraToWorld;
	Instances.clear();
	Ribbons.clear();
	Draws.clear();
	if (!PrepareTarget(Target))
	{
		return false;
	}
	const glm::mat4 View = glm::inverse(CameraToWorld);
	const auto IsSeen = [&](const FBounds& Bounds)
	{ return Frustum.Intersects(Bounds, glm::mat4(1.0f)) && !Occlusion.IsHidden(Bounds, glm::mat4(1.0f)); };
	bool bComplete = true;
	Scene.GetRegistry().ForEach<FParticleSystemComponent>(
		[&](FEntity Entity, const FParticleSystemComponent& System)
		{
			if (System.Particles.empty())
			{
				return;
			}
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			const FBounds Bounds = GetParticleBounds(System, World);
			if (!IsSeen(Bounds))
			{
				return;
			}
			if (Instances.size() + System.Particles.size() > MaxInstances)
			{
				if (!bLoggedTooMany)
				{
					bLoggedTooMany = true;
					PP_LOG(Renderer,
						   Warning,
						   "More than %u particles in one image: the others are not drawn",
						   MaxInstances);
				}
				return;
			}
			FParticleDraw Draw;
			Draw.bAdditive = System.Blend == EParticleBlend::Additive;
			Draw.bLit = System.bLit;
			if (System.TrailTime > 0.0f)
			{
				RibbonPoints.clear();
				for (size_t Index = 0; Index < System.Particles.size(); ++Index)
				{
					AddParticleTrail(System, Index, World, RibbonPoints);
				}
				// The particles' texture is theirs, not the trails'.
				Draw.BindingSet = GetBindingSet(InvalidTextureId, Textures);
				Draw.bSoft = true;
				AddRibbons(Draw, View);
				Draw.bSoft = false;
				bComplete = bComplete && Draw.BindingSet != nullptr;
			}
			if (System.MeshId != InvalidMeshId)
			{
				return;
			}
			Draw.First = static_cast<uint32>(Instances.size());
			AddInstances(System, World);
			Draw.Num = static_cast<uint32>(Instances.size()) - Draw.First;
			if (Draw.Num == 0)
			{
				return;
			}
			const float Middle = -(View * glm::vec4(Bounds.GetCenter(), 1.0f)).z;
			Draw.Depth = std::isfinite(Middle) ? Middle : 0.0f;
			Draw.BindingSet = GetBindingSet(System.TextureId, Textures);
			bComplete = bComplete && Draw.BindingSet != nullptr;
			Draws.push_back(Draw);
		});
	Scene.GetRegistry().ForEach<FTrailComponent>(
		[&](FEntity, const FTrailComponent& Trail)
		{
			RibbonPoints.clear();
			AddTrailRibbon(Trail, RibbonPoints);
			if (RibbonPoints.empty() || !IsSeen(GetRibbonBounds(RibbonPoints)))
			{
				return;
			}
			FParticleDraw Draw;
			Draw.bAdditive = Trail.Blend == EParticleBlend::Additive;
			Draw.bLit = Trail.bLit;
			Draw.bFlat = Trail.Facing == ETrailFacing::Entity;
			Draw.bSoft = Trail.TextureId >= Textures.size();
			Draw.BindingSet = GetBindingSet(Trail.TextureId, Textures, Trail.TextureLength > 0.0f && !Draw.bSoft);
			bComplete = bComplete && Draw.BindingSet != nullptr;
			AddRibbons(Draw, View);
		});
	std::stable_sort(
		Draws.begin(), Draws.end(), [](const FParticleDraw& A, const FParticleDraw& B) { return A.Depth > B.Depth; });

	if (!bComplete || !EnsureBuffer(InstanceBuffer, Instances.size(), sizeof(FInstance), "Particles") ||
		!EnsureBuffer(RibbonBuffer, Ribbons.size(), sizeof(FRibbonInstance), "Ribbons"))
	{
		PP_LOG(Renderer, Error, "Failed to create the resources to draw particles with");
		return false;
	}
	return true;
}

void FParticleRenderer::Upload(nvrhi::ICommandList& CommandList) const
{
	if (!Instances.empty())
	{
		CommandList.writeBuffer(InstanceBuffer, Instances.data(), Instances.size() * sizeof(FInstance));
	}
	if (!Ribbons.empty())
	{
		CommandList.writeBuffer(RibbonBuffer, Ribbons.data(), Ribbons.size() * sizeof(FRibbonInstance));
	}
}

void FParticleRenderer::Draw(nvrhi::ICommandList& CommandList,
							 nvrhi::IBindingSet& ViewSet,
							 uint32 FirstDraw,
							 uint32 NumDraws) const
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	nvrhi::GraphicsState State;
	State.framebuffer = Framebuffer;
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(Info.width), static_cast<float>(Info.height)));
	FParticleConstants Constants;
	Constants.NumSamples = static_cast<int32>(Info.sampleCount);
	const glm::vec3 Right = glm::normalize(glm::vec3(CameraToWorld[0]));
	const glm::vec3 Up = glm::normalize(glm::vec3(CameraToWorld[1]));
	for (const FParticleDraw& Particles : std::span(Draws).subspan(FirstDraw, NumDraws))
	{
		State.pipeline = Particles.bRibbon ? Pipeline->Ribbons : Pipeline->Particles;
		State.vertexBuffers = {nvrhi::VertexBufferBinding()
								   .setBuffer(Particles.bRibbon ? RibbonBuffer : InstanceBuffer)
								   .setSlot(0)
								   .setOffset(0)};
		State.bindings = {&ViewSet, Particles.BindingSet};
		CommandList.setGraphicsState(State);
		Constants.Right = glm::vec4(Right, Particles.bLit ? 1.0f : 0.0f);
		Constants.Up = glm::vec4(Up, Particles.bAdditive ? 1.0f : 0.0f);
		Constants.bFlat = Particles.bFlat ? 1 : 0;
		Constants.bSoft = Particles.bSoft ? 1 : 0;
		CommandList.setPushConstants(&Constants, sizeof(Constants));
		nvrhi::DrawArguments Arguments;
		// Two triangles, whose corners Quad.glsl knows.
		Arguments.vertexCount = 6;
		Arguments.instanceCount = Particles.Num;
		Arguments.startInstanceLocation = Particles.First;
		CommandList.draw(Arguments);
	}
}
