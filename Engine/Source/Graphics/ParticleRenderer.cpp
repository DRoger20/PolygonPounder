#include "Graphics/ParticleRenderer.h"

#include "Core/Log.h"
#include "Core/Particles.h"
#include "Graphics/BindingConventions.h"
#include "Graphics/BufferCapacity.h"

#include "ParticleMultisampled_frag.spv.h"
#include "Particle_frag.spv.h"
#include "Particle_vert.spv.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

namespace
{
// Must match the FParticles push constant block in Particle.vert and Particle.glsl.
struct FParticleConstants
{
	glm::vec4 Right{0.0f};
	glm::vec4 Up{0.0f};
	int32 NumSamples = 1;
	int32 Padding[3] = {};
};
static_assert(sizeof(FParticleConstants) == 48, "FParticleConstants must match the push constant block");

/** In one image: 64 MB of them. */
constexpr uint32 MaxInstances = 1u << 20;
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
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Particle_frag_spv, sizeof(Particle_frag_spv));
	MultisampledPixelShader = Device.CreateShader(
		nvrhi::ShaderType::Pixel, ParticleMultisampled_frag_spv, sizeof(ParticleMultisampled_frag_spv));
	if (!VertexShader || !PixelShader || !MultisampledPixelShader)
	{
		return false;
	}
	const auto MakeAttribute = [](const char* Name, size_t Offset)
	{
		return nvrhi::VertexAttributeDesc()
			.setName(Name)
			.setFormat(nvrhi::Format::RGBA32_FLOAT)
			.setOffset(static_cast<uint32>(Offset))
			.setElementStride(sizeof(FInstance))
			.setIsInstanced(true);
	};
	const nvrhi::VertexAttributeDesc Attributes[] = {
		MakeAttribute("POSITION", offsetof(FInstance, Place)),
		MakeAttribute("COLOR", offsetof(FInstance, Color)),
		MakeAttribute("STRETCH", offsetof(FInstance, Stretch)),
		MakeAttribute("TEXCOORD", offsetof(FInstance, UV)),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, static_cast<uint32>(std::size(Attributes)), VertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.setRegisterSpaceAndDescriptorSet(1);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FParticleConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	Sampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
	return InputLayout && BindingLayout && Sampler && ViewLayout && Dot;
}

bool FParticleRenderer::PrepareTarget(const FParticleTarget& Target)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	if (Depth.Get() != &Target.Depth)
	{
		Depth = &Target.Depth;
		BindingSets.clear();
	}
	Framebuffer = NvDevice->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(&Target.Color));
	if (!Framebuffer)
	{
		return false;
	}
	const uint32 NumSamples = Target.Color.getDesc().sampleCount;
	nvrhi::GraphicsPipelineHandle& Found = Pipelines[NumSamples];
	if (!Found)
	{
		nvrhi::GraphicsPipelineDesc Desc;
		Desc.inputLayout = InputLayout;
		Desc.VS = VertexShader;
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
		Found = NvDevice->createGraphicsPipeline(Desc, Framebuffer->getFramebufferInfo());
		if (!Found)
		{
			PP_LOG(Renderer, Error, "Failed to create the pipeline for particles");
		}
	}
	Pipeline = Found;
	return Pipeline != nullptr;
}

nvrhi::IBindingSet* FParticleRenderer::GetBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures)
{
	if (Id >= Textures.size())
	{
		Id = InvalidTextureId;
	}
	nvrhi::BindingSetHandle& BindingSet = BindingSets[Id];
	if (!BindingSet)
	{
		nvrhi::BindingSetDesc Desc;
		Desc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FParticleConstants)));
		Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Depth));
		Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Id == InvalidTextureId ? Dot.Get() : Textures[Id].Get()));
		Desc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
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

bool FParticleRenderer::Prepare(const FScene& Scene,
								const FFrustum& Frustum,
								const glm::mat4& InCameraToWorld,
								const FParticleTarget& Target,
								std::span<const nvrhi::TextureHandle> Textures)
{
	CameraToWorld = InCameraToWorld;
	Instances.clear();
	Draws.clear();
	if (!PrepareTarget(Target))
	{
		return false;
	}
	const glm::mat4 View = glm::inverse(CameraToWorld);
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
			if (!Frustum.Intersects(Bounds, glm::mat4(1.0f)))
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
			Draw.FirstParticle = static_cast<uint32>(Instances.size());
			AddInstances(System, World);
			Draw.NumParticles = static_cast<uint32>(Instances.size()) - Draw.FirstParticle;
			if (Draw.NumParticles == 0)
			{
				return;
			}
			const float Middle = -(View * glm::vec4(Bounds.GetCenter(), 1.0f)).z;
			Draw.Depth = std::isfinite(Middle) ? Middle : 0.0f;
			Draw.BindingSet = GetBindingSet(System.TextureId, Textures);
			Draw.bAdditive = System.Blend == EParticleBlend::Additive;
			Draw.bLit = System.bLit;
			bComplete = bComplete && Draw.BindingSet != nullptr;
			Draws.push_back(Draw);
		});
	std::stable_sort(
		Draws.begin(), Draws.end(), [](const FParticleDraw& A, const FParticleDraw& B) { return A.Depth > B.Depth; });

	if (!InstanceBuffer || InstanceBuffer->getDesc().byteSize < Instances.size() * sizeof(FInstance))
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetBufferCapacity(static_cast<uint32>(Instances.size()), MaxInstances) * sizeof(FInstance);
		Desc.isVertexBuffer = true;
		Desc.debugName = "Particles";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		InstanceBuffer = Device.GetDevice()->createBuffer(Desc);
	}
	if (!bComplete || !InstanceBuffer)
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
}

void FParticleRenderer::Draw(nvrhi::ICommandList& CommandList,
							 nvrhi::IBindingSet& ViewSet,
							 uint32 FirstDraw,
							 uint32 NumDraws) const
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(InstanceBuffer).setSlot(0).setOffset(0)};
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(Info.width), static_cast<float>(Info.height)));
	FParticleConstants Constants;
	Constants.NumSamples = static_cast<int32>(Info.sampleCount);
	const glm::vec3 Right = glm::normalize(glm::vec3(CameraToWorld[0]));
	const glm::vec3 Up = glm::normalize(glm::vec3(CameraToWorld[1]));
	for (const FParticleDraw& Particles : std::span(Draws).subspan(FirstDraw, NumDraws))
	{
		State.bindings = {&ViewSet, Particles.BindingSet};
		CommandList.setGraphicsState(State);
		Constants.Right = glm::vec4(Right, Particles.bLit ? 1.0f : 0.0f);
		Constants.Up = glm::vec4(Up, Particles.bAdditive ? 1.0f : 0.0f);
		CommandList.setPushConstants(&Constants, sizeof(Constants));
		nvrhi::DrawArguments Arguments;
		// Two triangles, whose corners Quad.glsl knows.
		Arguments.vertexCount = 6;
		Arguments.instanceCount = Particles.NumParticles;
		Arguments.startInstanceLocation = Particles.FirstParticle;
		CommandList.draw(Arguments);
	}
}
