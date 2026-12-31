#pragma once

#include "Core/Components.h"
#include "Core/Frustum.h"
#include "Core/Scene.h"
#include "Graphics/RenderDevice.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

/** The particles of one system, which one call draws. */
struct FParticleDraw
{
	/** How far in front of the camera their middle is, in metres. */
	float Depth = 0.0f;
	/** Its texture. */
	nvrhi::IBindingSet* BindingSet = nullptr;
	uint32 FirstParticle = 0;
	uint32 NumParticles = 0;
	bool bAdditive = false;
	bool bLit = false;
};

/** What particles are drawn into. */
struct FParticleTarget
{
	/** The scene's linear colour. */
	nvrhi::ITexture& Color;
	/**
	 * Of the solid things in it, with as many samples. It is read rather than tested against, so that particles fade
	 * where they go into something.
	 */
	nvrhi::ITexture& Depth;
};

/**
 * Draws the particles of a scene (FParticleSystemComponent) as pictures that face the camera. FRenderer owns one, and
 * draws them among the scene's blended meshes.
 */
class FParticleRenderer
{
public:
	/**
	 * ViewLayout is that of binding set 0, which has the view (View.glsl) and its lights. Dot is the texture of
	 * particles without one (MakeParticleDot). Returns nullptr (after logging) if the pipeline's resources cannot be
	 * created.
	 */
	static std::unique_ptr<FParticleRenderer>
	Create(FRenderDevice& Device, nvrhi::BindingLayoutHandle ViewLayout, nvrhi::TextureHandle Dot);

	/**
	 * Finds the particles that are in an image: GetDraws has them afterwards. Textures are the renderer's, by
	 * FTextureId. False (after logging) if they cannot be drawn.
	 */
	bool Prepare(const FScene& Scene,
				 const FFrustum& Frustum,
				 const glm::mat4& CameraToWorld,
				 const FParticleTarget& Target,
				 std::span<const nvrhi::TextureHandle> Textures);

	/** One for each system that is in the image, the farthest first. */
	const std::vector<FParticleDraw>& GetDraws() const { return Draws; }

	/** Records the upload of what Prepare found into the open CommandList. */
	void Upload(nvrhi::ICommandList& CommandList) const;

	/** Records NumDraws of GetDraws into the open CommandList. ViewSet is binding set 0. */
	void Draw(nvrhi::ICommandList& CommandList, nvrhi::IBindingSet& ViewSet, uint32 FirstDraw, uint32 NumDraws) const;

private:
	/** One particle, as Particle.vert reads it. */
	struct FInstance
	{
		/** xyz: its middle, w: how large it is across. */
		glm::vec4 Place{0.0f};
		glm::vec4 Color{1.0f};
		/** xyz: FParticleSprite::Stretch, w: how far it is turned. */
		glm::vec4 Stretch{0.0f};
		/** The texture coordinates of its image's top left and bottom right. */
		glm::vec4 UV{0.0f, 0.0f, 1.0f, 1.0f};
	};

	/** An instance and how far in front of the camera it is. */
	struct FSortedInstance
	{
		float Depth = 0.0f;
		uint32 Index = 0;
	};

	explicit FParticleRenderer(FRenderDevice& InDevice);

	bool Initialize();
	bool PrepareTarget(const FParticleTarget& Target);
	/** Adds the particles that can be seen of a system to Instances, sorted if their order matters. */
	void AddInstances(const FParticleSystemComponent& System, const glm::mat4& World);
	nvrhi::IBindingSet* GetBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures);

	FRenderDevice& Device;
	nvrhi::BindingLayoutHandle ViewLayout;
	nvrhi::TextureHandle Dot;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	/** For a target with several samples per pixel. */
	nvrhi::ShaderHandle MultisampledPixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::SamplerHandle Sampler;
	/** By the number of samples. */
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> Pipelines;
	/** The target's depth, which is in all BindingSets. */
	nvrhi::TextureHandle Depth;
	/** By FTextureId; InvalidTextureId is Dot. */
	std::unordered_map<FTextureId, nvrhi::BindingSetHandle> BindingSets;
	nvrhi::BufferHandle InstanceBuffer;
	bool bLoggedTooMany = false;

	// The image being drawn, kept for their memory.
	nvrhi::FramebufferHandle Framebuffer;
	nvrhi::IGraphicsPipeline* Pipeline = nullptr;
	glm::mat4 CameraToWorld{1.0f};
	std::vector<FInstance> Instances;
	std::vector<FParticleDraw> Draws;
	std::vector<FInstance> Unsorted;
	std::vector<FSortedInstance> Order;
};
