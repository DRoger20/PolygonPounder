#pragma once

#include "Core/CoreTypes.h"
#include "Core/Frustum.h"
#include "Graphics/LightShadows.h"
#include "Graphics/LocalLights.h"
#include "Graphics/RenderDevice.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <vector>

class FScene;

/**
 * What the mesh shader reads of the point and spot lights in a view (LocalLights.glsl): the lights, which of them shine
 * where, and the images of their shadows, which FRenderer draws. It owns one.
 */
class FLocalLighting
{
public:
	/** Returns nullptr (after logging) if its resources cannot be created. */
	static std::unique_ptr<FLocalLighting> Create(FRenderDevice& Device);

	/** What binding set 0 of the mesh shader needs for it. */
	static void AddToLayout(nvrhi::BindingLayoutDesc& Layout);
	void AddToSet(nvrhi::BindingSetDesc& Set) const;

	/**
	 * Finds the lights of an image and room for them and their shadows, in an atlas of AtlasSize x AtlasSize pixels (a
	 * power of two, or 0 for no shadows). Occlusion is of the same view. False (after logging) if there is no memory
	 * for them. Sets bOutNewResources if binding sets with what AddToSet gives have to be made again.
	 */
	bool Prepare(const FScene& Scene,
				 const FCameraView& View,
				 float AspectRatio,
				 const FOcclusionBuffer& Occlusion,
				 uint32 AtlasSize,
				 bool& bOutNewResources);

	/** Finds what to draw into the images of the shadows (FShadowFace::Casters). */
	void FindCasters(std::span<const FShadowMesh> Meshes) { FindShadowCasters(Lights, Meshes, Shadows); }

	/** Records what Prepare found into the open CommandList, and clears the atlas if there is something to draw. */
	void Upload(nvrhi::ICommandList& CommandList) const;

	/** FView::LocalLightParams in View.glsl. */
	glm::vec4 GetViewParams() const;

	uint32 GetNumLights() const { return static_cast<uint32>(Lights.size()); }
	/** The images to draw into the atlas; those with a Size of 0 are not needed. */
	const std::vector<FShadowFace>& GetShadowFaces() const { return Shadows.Faces; }
	nvrhi::IFramebuffer* GetShadowFramebuffer() const { return ShadowFramebuffer; }

private:
	explicit FLocalLighting(FRenderDevice& InDevice);

	bool CreateShadowAtlas(uint32 Size);
	bool EnsureBuffers(bool& bOutNewResources);
	bool EnsureBuffer(nvrhi::BufferHandle& Buffer, size_t NumNeeded, uint32 Max, uint32 Stride, const char* DebugName);

	FRenderDevice& Device;
	/** Atlas of depth images, 1 x 1 until a light needs it. */
	nvrhi::TextureHandle ShadowAtlas;
	nvrhi::FramebufferHandle ShadowFramebuffer;
	nvrhi::BufferHandle LightBuffer;
	nvrhi::BufferHandle ClusterBuffer;
	nvrhi::BufferHandle ClusterLightBuffer;
	// Of the image that is being drawn.
	std::vector<FLocalLight> Lights;
	FLightClusters Clusters;
	FLightShadows Shadows;
	bool bLoggedTooManyLights = false;
	bool bLoggedNoRoom = false;
};
