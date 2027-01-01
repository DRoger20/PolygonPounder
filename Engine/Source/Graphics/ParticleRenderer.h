#pragma once

#include "Core/Components.h"
#include "Core/Frustum.h"
#include "Core/OcclusionCulling.h"
#include "Core/Scene.h"
#include "Core/Trails.h"
#include "Graphics/RenderDevice.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

/** The particles of one system, or ribbons, which one call draws. */
struct FParticleDraw
{
	/** How far in front of the camera their middle is, in metres. */
	float Depth = 0.0f;
	/** Its texture. */
	nvrhi::IBindingSet* BindingSet = nullptr;
	/** Of the particles, or of the pieces of ribbons. */
	uint32 First = 0;
	uint32 Num = 0;
	bool bAdditive = false;
	bool bLit = false;
	/** These are ribbons. */
	bool bRibbon = false;
	/** The ribbons lie in the world as their points say, rather than facing the camera. */
	bool bFlat = false;
	/** They have no texture, and are soft at the edges. */
	bool bSoft = false;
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
 * Draws the particles of a scene (FParticleSystemComponent) as pictures that face the camera, and the trails of those
 * and of entities (FTrailComponent) as ribbons. FRenderer owns one, and draws them among the scene's blended meshes.
 * Particles that are meshes are the renderer's own.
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
	 * Finds the particles that are in an image and not hidden: GetDraws has them afterwards. Textures are the
	 * renderer's, by FTextureId. False (after logging) if they cannot be drawn.
	 */
	bool Prepare(const FScene& Scene,
				 const FFrustum& Frustum,
				 const FOcclusionBuffer& Occlusion,
				 const glm::mat4& CameraToWorld,
				 const FParticleTarget& Target,
				 std::span<const nvrhi::TextureHandle> Textures);

	/** One for each system, and for its trails or an entity's, that is in the image, the farthest first. */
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

	/** A piece of a ribbon between two of its points, as Ribbon.vert reads it: the newer one first. */
	struct FRibbonInstance
	{
		/** xyz: the point, w: how wide it is there. */
		glm::vec4 Places[2];
		glm::vec4 Colors[2];
		/** xyz: the way of the ribbon there, or its side if it does not face the camera, w: FRibbonPoint::Along. */
		glm::vec4 Across[2];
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
	/** Adds what RibbonPoints have to Ribbons and, if that is something, a draw for it to Draws. */
	void AddRibbons(const FParticleDraw& Draw, const glm::mat4& View);
	/** bRepeat is for textures that repeat from top to bottom. */
	nvrhi::IBindingSet*
	GetBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures, bool bRepeat = false);
	nvrhi::GraphicsPipelineHandle CreatePipeline(bool bRibbon, uint32 NumSamples);
	/** Makes a buffer large enough for so many of something. */
	bool EnsureBuffer(nvrhi::BufferHandle& Buffer, size_t Num, size_t Stride, const char* Name);

	FRenderDevice& Device;
	nvrhi::BindingLayoutHandle ViewLayout;
	nvrhi::TextureHandle Dot;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle RibbonVertexShader;
	nvrhi::ShaderHandle PixelShader;
	/** For a target with several samples per pixel. */
	nvrhi::ShaderHandle MultisampledPixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::InputLayoutHandle RibbonInputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::SamplerHandle Sampler;
	nvrhi::SamplerHandle RepeatSampler;
	/** For particles and for ribbons. */
	struct FPipelines
	{
		nvrhi::GraphicsPipelineHandle Particles;
		nvrhi::GraphicsPipelineHandle Ribbons;
	};
	/** By the number of samples. */
	std::unordered_map<uint32, FPipelines> Pipelines;
	/** The target's depth, which is in all BindingSets. */
	nvrhi::TextureHandle Depth;
	/** By FTextureId; InvalidTextureId is Dot. */
	std::unordered_map<FTextureId, nvrhi::BindingSetHandle> BindingSets;
	std::unordered_map<FTextureId, nvrhi::BindingSetHandle> RepeatBindingSets;
	nvrhi::BufferHandle InstanceBuffer;
	nvrhi::BufferHandle RibbonBuffer;
	bool bLoggedTooMany = false;

	// The image being drawn, kept for their memory.
	nvrhi::FramebufferHandle Framebuffer;
	const FPipelines* Pipeline = nullptr;
	glm::mat4 CameraToWorld{1.0f};
	std::vector<FInstance> Instances;
	std::vector<FRibbonInstance> Ribbons;
	std::vector<FRibbonPoint> RibbonPoints;
	std::vector<FParticleDraw> Draws;
	std::vector<FInstance> Unsorted;
	std::vector<FSortedInstance> Order;
};
