#pragma once

#include "Core/Components.h"
#include "Core/EnvironmentMap.h"
#include "Core/HdrImage.h"
#include "Core/ImageData.h"
#include "Core/LandscapeLibrary.h"
#include "Core/MeshData.h"
#include "Core/OcclusionCulling.h"
#include "Core/Scene.h"
#include "Core/WidgetLayout.h"
#include "Graphics/GpuMesh.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/ShadowCascades.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

/** How HDR scene colour is mapped to the displayable range. */
enum class ETonemapper : uint8
{
	/** Clamp only, no colour space conversion. The output is the linear HDR value, useful for tests and data. */
	Linear,
	Reinhard,
	/** Filmic ACES approximation. */
	ACES,
};

/** Screen space ambient occlusion (horizon based, from a depth pre-pass). It darkens ambient and image based light. */
struct FAmbientOcclusionSettings
{
	bool bEnabled = true;
	/** Maximum occlusion distance in world units. */
	float Radius = 0.5f;
	/** 0 = no effect, 1 = full strength. */
	float Intensity = 1.0f;
	/** Contrast: visibility is raised to this power. */
	float Power = 1.5f;
};

/** A camera that is not part of the scene, such as the editor's: where it is and how it projects. */
struct FRenderView : FCameraView
{
	/**
	 * Entities whose meshes get an outline (the editor's selection). The outline follows the whole silhouette, also
	 * where other meshes hide it. Widgets get a frame. Only the listed entities count, not their children.
	 */
	std::vector<FEntity> Outlined;
	/** Outline colour, authored for display like UI colours; alpha blends it over the image. */
	glm::vec4 OutlineColor{1.0f, 0.6f, 0.1f, 1.0f};
	/** Outline thickness in pixels. */
	int32 OutlineWidth = 2;
	/**
	 * Triangles in the world, three corners each, that are drawn over the image where nothing in the scene hides them,
	 * from both sides: what an editor shows of a scene that has no mesh of its own, such as the nav mesh. They have to
	 * be there until Render returns.
	 */
	std::span<const glm::vec3> Overlay;
	/** Their colour, authored for display; alpha blends it over the image. */
	glm::vec4 OverlayColor{0.1f, 0.8f, 0.3f, 0.4f};
	/** Draws the scene's user interface (its widgets) over the image, with a frame around the outlined widgets. */
	bool bDrawWidgets = true;
	/**
	 * Images for what cannot be seen itself, over the scene and below its widgets. What is in front of them hides them,
	 * and those of outlined entities have the outline's colour.
	 */
	std::vector<FViewIcon> Icons;
	/**
	 * Lights a scene that has no light and no environment of its own, from over the viewer's shoulder and without
	 * shadows: for tools that show things on their own.
	 */
	bool bWorkLight = false;
};

/**
 * A matrix applied after a projection that blows one pixel of a ViewSize image up to the whole clip space square, so a
 * 1x1 target sees exactly what that pixel covers (picking). Pixel counts from the top left; clip space y points up.
 */
glm::mat4 MakePickMatrix(const glm::uvec2& ViewSize, const glm::uvec2& Pixel);

struct FTonemapSettings
{
	ETonemapper Mode = ETonemapper::ACES;
	/** Linear scale applied to scene colour before tone mapping. */
	float Exposure = 1.0f;
};

/** What the last image took to draw: how much of the scene is in it, and how much work that was. */
struct FRenderStats
{
	/** The scene's meshes, without those farther away than their MaxDrawDistance. */
	uint32 NumMeshes = 0;
	/** Those that can be seen; the others are outside the image or hidden. They may still cast shadows into it. */
	uint32 NumVisibleMeshes = 0;
	/** Those that would be in the image if others were not in front of them (FOcclusionBuffer). */
	uint32 NumHiddenMeshes = 0;
	/** Calls that draw meshes, in all passes together. One draws all copies of a mesh that have the same textures. */
	uint32 NumDrawCalls = 0;
	/** The triangles of the meshes those calls draw. */
	uint64 NumTriangles = 0;
	/** The parts of the directional light's shadow map that were drawn (FitShadowCascades), 0 without shadows. */
	uint32 NumShadowCascades = 0;
	/** The point and spot lights that may shine on something in the image. */
	uint32 NumLocalLights = 0;
	/** The images drawn for their shadows: one for a spot light, up to six for a point light. */
	uint32 NumLightShadowFaces = 0;
	/** The particles that were drawn, and the systems they are of, each of which takes one call. */
	uint32 NumParticles = 0;
	uint32 NumParticleSystems = 0;
	/** Of the ribbons of particles and FTrailComponents. */
	uint32 NumTrailPieces = 0;
};

/** Where a line meets the surface of the scene's meshes. */
struct FSurfaceHit
{
	FEntity Entity;
	glm::vec3 Position{0.0f};
	/** Of length 1, towards where the line came from. */
	glm::vec3 Normal{0.0f, 1.0f, 0.0f};
	/** From where the line began, in metres. */
	float Distance = 0.0f;
};

struct FLandscapeTileDraw;
// Defined in Renderer.cpp.
struct FMeshBatch;
struct FMeshDraw;
struct FObjectData;
struct FCompiledMaterial;
struct FGpuMaterial;
struct FMaterialInstance;
class FFrustum;
class FLandscapeRenderer;
class FLocalLighting;
class FMaterialLibrary;
class FMeshSkinner;
class FOverlayRenderer;
class FParticleRenderer;
class FWidgetRenderer;

/** An image and its mip maps, as the GPU takes them (FRenderer::PrepareTexture). */
struct FPreparedTexture
{
	/** The image itself first; none if that was invalid. */
	std::vector<FImageData> Levels;
	bool bSRGB = false;
};

/** What a panorama gives off, as shaders read it (FRenderer::PrepareEnvironment). */
struct FPreparedEnvironment
{
	/** From sharp to blurred, as rougher surfaces reflect it; none if the panorama was invalid. */
	std::vector<FHdrImage> Levels;
	FSphericalHarmonics9 Irradiance;
};

/**
 * Forward renderer: draws every FMeshRendererComponent as seen by the first FCameraComponent, with depth testing,
 * one directional light with PCSS soft shadows in cascades, any number of point and spot lights with such shadows
 * (FLocalLighting), screen space ambient occlusion, a constant ambient term and optional image based lighting
 * (FEnvironmentComponent). The scene is shaded in linear HDR (RGBA16F), with several
 * samples per pixel for smooth edges (SetAntiAliasing), and then tone mapped into the caller's target; every mode
 * except ETonemapper::Linear also applies the sRGB transfer function unless the target format is an sRGB format (which
 * the hardware encodes). The scene's user interface (FWidgetComponent) is drawn over that (FWidgetRenderer).
 *
 * Skinned meshes are drawn in the pose of the closest FAnimationPlayerComponent above them, or on their own entity
 * (FMeshSkinner), and as they are in their file without one.
 *
 * The particles of FParticleSystemComponents, and trails, are drawn among the blended meshes (FParticleRenderer): of
 * both, what is farther away comes first. Particles that are meshes are drawn as all meshes are.
 *
 * Only what is in the image is drawn into it, and only what can cast a shadow into it is drawn for shadows. What is
 * behind something large is left out too (FOcclusionBuffer), and meshes in the distance are drawn with fewer triangles
 * (FMeshData::Levels), as far as nobody can see that. Copies of a mesh whose materials have the same textures are drawn
 * together, whatever their colours and other values.
 */
class FRenderer
{
public:
	/** Returns nullptr (after logging) if the pipeline resources cannot be created. */
	static std::unique_ptr<FRenderer> Create(FRenderDevice& InDevice);

	~FRenderer();

	FRenderer(const FRenderer&) = delete;
	FRenderer& operator=(const FRenderer&) = delete;

	/** Uploads a mesh and returns its id, or InvalidMeshId if the data is invalid. */
	FMeshId CreateMesh(const FMeshData& Data);

	bool IsValidMesh(FMeshId Id) const;

	/**
	 * The shape of a mesh, kept in main memory for collision (see FMeshGeometrySource), or nullptr if the id is
	 * invalid. That of a skinned one is in no pose. It never changes, but creating another mesh moves it: do not hold
	 * on to the pointer.
	 */
	const FMeshGeometry* GetMeshGeometry(FMeshId Id) const;
	uint32 GetNumMeshes() const { return static_cast<uint32>(Meshes.size()); }

	/**
	 * Uploads an image as a sampled 2D texture and returns its id, or InvalidTextureId if the image is invalid.
	 * bGenerateMips builds a full mip chain on the CPU. bSRGB marks the data as sRGB encoded so sampling
	 * converts it to linear.
	 */
	FTextureId CreateTexture(const FImageData& Image, bool bGenerateMips = true, bool bSRGB = false);

	/** Does the part of CreateTexture's work that needs no renderer: any thread can call it. */
	static FPreparedTexture PrepareTexture(FImageData Image, bool bGenerateMips = true, bool bSRGB = false);
	FTextureId CreateTexture(const FPreparedTexture& Texture);

	bool IsValidTexture(FTextureId Id) const;
	uint32 GetNumTextures() const { return static_cast<uint32>(Textures.size()); }

	/**
	 * Makes a material from the Material Editor ready for FMeshRendererComponent::MaterialId, with a texture for each
	 * that it has: an invalid one is white, or flat where it is a normal map. A material that cannot be drawn with,
	 * because it was not compiled or only for another version of the engine, has an id nevertheless, and its meshes a
	 * colour that nobody overlooks.
	 */
	FMaterialId CreateMaterial(const FMaterialInstance& Material, std::span<const FTextureId> MaterialTextures);

	/** Puts another one in the place of a material, for all meshes that have it. False if there is none. */
	bool
	ReplaceMaterial(FMaterialId Id, const FMaterialInstance& Material, std::span<const FTextureId> MaterialTextures);

	bool IsValidMaterial(FMaterialId Id) const;
	/** The compiled form of a material, null if it has none that can be used. */
	std::shared_ptr<const FCompiledMaterial> GetCompiledMaterial(FMaterialId Id) const;

	/** The time in seconds that materials move with. It stands still unless somebody sets it. */
	void SetTime(double Seconds) { Time = Seconds; }

	/**
	 * Registers an equirectangular HDR environment for image based lighting and returns its id, or
	 * InvalidEnvironmentId if the image is invalid. The image is reduced to at most MaxWidth pixels wide; the CPU
	 * builds the SH9 diffuse irradiance and the GGX prefiltered mip chain (which can take a moment for large maps).
	 * Use it by adding an FEnvironmentComponent to an entity.
	 */
	FEnvironmentId CreateEnvironment(const FHdrImage& Image, uint32 MaxWidth = 512);

	/** Does the part of CreateEnvironment's work that needs no renderer, nearly all of it: any thread can call it. */
	static FPreparedEnvironment PrepareEnvironment(const FHdrImage& Image, uint32 MaxWidth = 512);
	FEnvironmentId CreateEnvironment(const FPreparedEnvironment& Environment);

	bool IsValidEnvironment(FEnvironmentId Id) const;
	uint32 GetNumEnvironments() const { return static_cast<uint32>(Environments.size()); }

	/**
	 * Reads a TrueType or OpenType font file's bytes for the texts of the user interface (FTextBlockComponent), or
	 * returns InvalidFontId after logging why it cannot. Name is for messages.
	 */
	FFontId LoadFont(std::vector<uint8> Data, std::string Name);

	bool IsValidFont(FFontId Id) const;

	/**
	 * Renders the scene into ColorTarget (a 2D render target) as seen by View, or without one by the scene's first
	 * camera entity. The depth buffer is managed internally and resized to match. Returns false if the target is
	 * unusable (nothing is drawn) or there is no view and the scene has no camera (the target is then cleared to a
	 * neutral colour, so a presented frame is never garbage, with the scene's user interface over it).
	 */
	bool Render(const FScene& Scene, nvrhi::ITexture* ColorTarget, const FRenderView* View = nullptr);

	/**
	 * The entity whose widget (FindWidgetAt, if View draws them) or else mesh is visible at a pixel, or NullEntity
	 * where nothing is (or the pixel lies outside the image). A widget in the world is not where Render hides it behind
	 * meshes. ViewSize is the size in pixels of the image View is shown
	 * at and Pixel a position in it from the top left. Meshes are culled and depth tested as Render draws them, and
	 * holes in cutout surfaces and the invisible parts of blended ones let clicks through. Only that pixel is rendered,
	 * but the call waits for the GPU: it is meant for clicks, not for every frame.
	 */
	FEntity Pick(const FScene& Scene, const FRenderView& View, const glm::uvec2& ViewSize, const glm::vec2& Pixel);

	/**
	 * The world space box around the meshes of the given entities as Render draws them (each mesh's bounds moved by
	 * its world matrix, or a box that its pose fits in), or nullopt if none of them has a mesh. Children are not
	 * included unless listed.
	 */
	std::optional<FBounds> GetWorldBounds(const FScene& Scene, std::span<const FEntity> Entities) const;

	/**
	 * The first surface of a mesh on the way from Origin along Direction, at most MaxDistance metres away, as Render
	 * draws them: from the front only unless they are double sided. Colliders do not matter, holes in cutout surfaces
	 * are closed, and skinned meshes are as in their file. The meshes of Ignored are left out. It is worked out on the
	 * CPU, without waiting for the GPU, from every triangle of the meshes whose box is in the way.
	 */
	std::optional<FSurfaceHit> Raycast(const FScene& Scene,
									   const glm::vec3& Origin,
									   const glm::vec3& Direction,
									   float MaxDistance,
									   std::span<const FEntity> Ignored = {}) const;

	/** Constant ambient light added to every surface. */
	void SetAmbientColor(const glm::vec3& NewAmbient) { AmbientColor = NewAmbient; }

	/**
	 * Resolution of the directional light's shadow maps (square depth textures, MaxShadowCascades of them). The point
	 * and spot lights share one of twice that, or a little less if it is no power of two. 0 disables shadows entirely.
	 * The default is 2048. Existing contents are discarded.
	 */
	bool SetShadowMapSize(uint32 Size);
	uint32 GetShadowMapSize() const { return ShadowMapSize; }

	/**
	 * How many samples each pixel has where the scene is drawn (MSAA): what makes edges smooth, for the memory of as
	 * many images and the time to fill them; surfaces are shaded once per pixel nevertheless. 1 is no anti-aliasing,
	 * and the default is 4. Takes the most of 1, 2, 4 and 8 that the device supports and that are not more than
	 * MaxSamples.
	 */
	void SetAntiAliasing(uint32 MaxSamples);
	/** The samples each pixel has. */
	uint32 GetAntiAliasing() const { return NumSamples; }

	void SetTonemapSettings(const FTonemapSettings& NewSettings) { Tonemap = NewSettings; }
	const FTonemapSettings& GetTonemapSettings() const { return Tonemap; }

	void SetAmbientOcclusionSettings(const FAmbientOcclusionSettings& NewSettings) { AmbientOcclusion = NewSettings; }
	const FAmbientOcclusionSettings& GetAmbientOcclusionSettings() const { return AmbientOcclusion; }

	/**
	 * Whether meshes, lights and particles that are behind something large are left out, which costs a little time and
	 * changes nothing in the image. On by default; views of few meshes do without.
	 */
	void SetOcclusionCulling(bool bEnabled) { bOcclusionCulling = bEnabled; }

	/** The landscapes that scenes name, for all who need the ground. */
	FLandscapeLibrary& GetLandscapes() { return Landscapes; }
	const FLandscapeLibrary& GetLandscapes() const { return Landscapes; }

	/** Of the last call of Render that had a camera. */
	const FRenderStats& GetStats() const { return Stats; }

private:
	explicit FRenderer(FRenderDevice& InDevice);

	/** How many textures a material reads: base colour, normal, metallic, roughness, occlusion, emissive. */
	static constexpr size_t NumMaterialTextures = 6;
	/** The textures one draw's material reads, InvalidTextureId where the default is used. */
	using FMaterialTextures = std::array<FTextureId, NumMaterialTextures>;

	/** The passes that draw the scene's meshes. */
	enum class EMeshPass : uint32
	{
		Color,
		/** The depth the colour pass will have, for ambient occlusion. Without blended surfaces. */
		Prepass,
		Shadow,
		Pick,
		OutlineMask,
	};

	struct FMaterialSet
	{
		nvrhi::BindingSetHandle Set;
		/** Different for each set of textures, for sorting. */
		uint32 Index = 0;
	};

	struct FGpuEnvironment
	{
		nvrhi::TextureHandle Texture;
		FSphericalHarmonics9 SH;
		float HighestMip = 0.0f;
	};

	bool Initialize();
	bool CreateShadowResources(uint32 Size);
	bool CreateAmbientOcclusionTextures(uint32 Width, uint32 Height);
	void RebuildAmbientOcclusionBindings();
	nvrhi::IGraphicsPipeline* GetPostPipeline(nvrhi::GraphicsPipelineHandle& Cache,
											  nvrhi::IShader* InPixelShader,
											  nvrhi::IBindingLayout* Layout,
											  nvrhi::IFramebuffer* Framebuffer,
											  const char* DebugName,
											  bool bWritesDepth = false);
	nvrhi::TextureHandle UploadEnvironmentTexture(const std::vector<FHdrImage>& Chain, const char* DebugName);
	/** Rebuilds the mesh passes' binding set 0 (view constants, environment, shadow map, ambient occlusion). */
	void RebuildBindingSets(nvrhi::ITexture* Environment);
	/**
	 * Binding set 1 of the mesh passes that read materials, made on first use for each set of textures. Colour textures
	 * (base colour, emissive) are read in their own format, the others as linear data (an RGBA8_UNORM view). Null if it
	 * cannot be made.
	 */
	const FMaterialSet* GetMaterialSet(const FMeshRendererComponent& Material);
	/** For each texture of a material the one it is drawn with; one at least. */
	std::vector<nvrhi::ITexture*> FindTextures(const FMaterialInstance& Material,
											   std::span<const FTextureId> MaterialTextures) const;
	nvrhi::IGraphicsPipeline* GetSkyPipeline(nvrhi::IFramebuffer* Framebuffer);
	/** Textures are typeless, so that a material can view an sRGB texture as linear data. */
	nvrhi::TextureHandle UploadTexture(const FPreparedTexture& Prepared, const char* DebugName);
	// The bits of a mesh pipeline's key: the lowest are the pass (EMeshPass).
	static constexpr uint32 PassKeyMask = 0xFFu;
	static constexpr uint32 ClockwiseKey = 1u << 8;
	static constexpr uint32 BothSidesKey = 1u << 9;
	static constexpr uint32 AlphaTestKey = 1u << 10;
	static constexpr uint32 BlendedKey = 1u << 11;
	/** The ground of a landscape, which has a shader of its own in the colour pass. */
	static constexpr uint32 GroundKey = 1u << 12;
	/** From here on, the program of a material from the Material Editor (FGpuMaterial::Program), or 0. */
	static constexpr uint32 ProgramKeyShift = 13;

	/**
	 * The key of the pipeline that draws a mesh in a pass. Mirrored draws (a world matrix with a negative determinant,
	 * from a negative scale) turn their triangles clockwise on screen, so their pipeline takes clockwise faces as the
	 * front.
	 */
	static uint32 GetMeshPipelineKey(EMeshPass Pass, const FMeshDraw& Draw);
	/** False for pipelines without a pixel shader: they write the depth of solid surfaces, whatever they are made of.
	 */
	static bool ReadsMaterial(uint32 PipelineKey);
	/** Makes the pipeline on first use. Framebuffer is the pass's; each pass always has the same formats. */
	nvrhi::IGraphicsPipeline* GetMeshPipeline(uint32 Key, nvrhi::IFramebuffer* Framebuffer);
	/**
	 * Finds the scene's meshes for the passes of one image of ImageHeight pixels: fills Draws, and DrawOrder with them
	 * sorted so that those that can be drawn together are next to each other. Each gets the simplest of its levels that
	 * looks the same from View. False if a material's binding set cannot be made.
	 */
	bool GatherDraws(const FScene& Scene, const FCameraView& View, uint32 ImageHeight);
	/** Makes the scene's landscapes ready and tells AddTile of each of their tiles. False if they cannot be drawn. */
	bool GatherLandscapes(
		const FScene& Scene,
		const std::function<void(
			FEntity Entity, const FLandscapeTileDraw& Tile, nvrhi::IBindingSet* Look, const FMeshRendererComponent&)>&
			AddTile);
	/** Finds which of the visible Draws are behind others: fills Occlusion, and marks them. */
	void FindHiddenDraws(const FCameraView& View, const glm::mat4& ViewProjection, uint32 Width, uint32 Height);
	/**
	 * Puts what a pass draws, as indices in Draws, into batches in that order, and adds what the shaders read of it to
	 * Objects and Instances. False if a pipeline cannot be made.
	 */
	bool AddBatches(EMeshPass Pass,
					std::span<const uint32> DrawIndices,
					nvrhi::IFramebuffer* Framebuffer,
					std::vector<FMeshBatch>& OutBatches);
	/** Makes the buffers large enough for Objects and Instances, before recording. False if they cannot be created. */
	bool EnsureObjectBuffers();
	/** Records the upload of Objects and Instances into the open CommandList. */
	void UploadObjects();
	/**
	 * Records batches into the open CommandList. State has the framebuffer and the viewport. ViewProjection is for the
	 * passes that draw shapes alone; null for those that have the view in binding set 0.
	 */
	void DrawBatches(nvrhi::GraphicsState& State,
					 const std::vector<FMeshBatch>& Batches,
					 const glm::mat4* ViewProjection = nullptr);
	bool EnsureDepthTexture(uint32 Width, uint32 Height);
	/** Finds the particles of an image, and makes ParticleRenderer when a scene has some for the first time. */
	bool PrepareParticles(const FScene& Scene, const FFrustum& Frustum, const glm::mat4& CameraToWorld);
	/** Records the pass that fills SceneDepth from DepthTexture, unless they are one, into the open CommandList. */
	void ResolveDepth();
	bool EnsureHdrTexture(uint32 Width, uint32 Height);
	nvrhi::IGraphicsPipeline* GetTonemapPipeline(nvrhi::IFramebuffer* Framebuffer);
	/** Creates the picking pass on first use, so renderers that never pick do not pay for it. */
	bool EnsurePickResources();
	/** Creates the outline passes on first use and sizes the mask to the target. */
	bool EnsureOutlineResources(uint32 Width, uint32 Height);
	nvrhi::IGraphicsPipeline* GetOutlinePipeline(nvrhi::IFramebuffer* Framebuffer);
	/** Records View's outline over the target into the open CommandList: around Batches, its outlined meshes. */
	void DrawOutline(const FRenderView& View,
					 const std::vector<FMeshBatch>& Batches,
					 const glm::mat4& ViewProjection,
					 nvrhi::IFramebuffer* TargetFramebuffer,
					 nvrhi::IGraphicsPipeline* Pipeline,
					 bool bSRGBTarget);
	/**
	 * Records the scene's user interface over the target into the open CommandList, if View (null for the scene's
	 * camera) has it. Depth is that of what the target shows, or null if that is nothing.
	 */
	void
	DrawWidgets(const FScene& Scene, nvrhi::ITexture& ColorTarget, nvrhi::ITexture* Depth, const FRenderView* View);

	FRenderDevice& Device;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	/** Leaves out the holes of cutout surfaces in passes that write only depth. */
	nvrhi::ShaderHandle AlphaTestPixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	// Shadows, picking and the outline mask draw shapes alone: their set 0 is where they are seen from, and the
	// objects.
	nvrhi::ShaderHandle SilhouetteVertexShader;
	/** The same for materials from the Material Editor, whose opacity may depend on more than texture coordinates. */
	nvrhi::ShaderHandle SurfaceVertexShader;
	nvrhi::InputLayoutHandle SilhouetteInputLayout;
	nvrhi::BindingLayoutHandle SilhouetteBindingLayout;
	nvrhi::BindingSetHandle SilhouetteBindingSet;
	// By pass, mirroring and what the material asks for (see GetMeshPipeline).
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> MeshPipelines;
	// The colour pass and the pre-pass: set 0 is the view. Set 1 is the material, in every pass that reads it.
	nvrhi::BindingLayoutHandle ViewBindingLayout;
	nvrhi::BindingLayoutHandle MaterialBindingLayout;
	nvrhi::BindingSetHandle ViewBindingSet;
	std::map<FMaterialTextures, FMaterialSet> MaterialSets;
	nvrhi::SamplerHandle Sampler;
	nvrhi::TextureHandle WhiteTexture;
	/** (0.5, 0.5, 1): the default normal map; bound but not read, since draws without a normal map skip it. */
	nvrhi::TextureHandle FlatNormalTexture;
	std::vector<nvrhi::TextureHandle> Textures;
	nvrhi::BufferHandle ViewConstants;
	/** What the shaders read of each mesh (FObjectData). */
	nvrhi::BufferHandle ObjectBuffer;
	/** For each copy of a mesh that a batch draws, its index in ObjectBuffer. */
	nvrhi::BufferHandle InstanceBuffer;
	nvrhi::CommandListHandle CommandList;
	uint32 NumSamples = 4;
	/** What the scene is drawn to, with NumSamples samples for each pixel. */
	nvrhi::TextureHandle DepthTexture;
	nvrhi::TextureHandle HdrTexture;
	/** The scene's depth with one sample per pixel, for reading it: DepthTexture itself without anti-aliasing. */
	nvrhi::TextureHandle SceneDepth;
	nvrhi::FramebufferHandle SceneDepthFramebuffer;
	nvrhi::ShaderHandle DepthResolvePixelShader;
	nvrhi::BindingLayoutHandle DepthResolveBindingLayout;
	nvrhi::BindingSetHandle DepthResolveBindingSet;
	nvrhi::GraphicsPipelineHandle DepthResolvePipeline;
	nvrhi::ShaderHandle FullscreenVertexShader;
	nvrhi::ShaderHandle TonemapPixelShader;
	/** For a HdrTexture with several samples. */
	nvrhi::ShaderHandle TonemapResolvePixelShader;
	nvrhi::BindingLayoutHandle TonemapBindingLayout;
	nvrhi::BindingSetHandle TonemapBindingSet;
	nvrhi::SamplerHandle ClampSampler;
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> TonemapPipelines;
	FTonemapSettings Tonemap;
	nvrhi::ShaderHandle SkyPixelShader;
	nvrhi::SamplerHandle EnvironmentSampler;
	nvrhi::TextureHandle DummyEnvironment;
	nvrhi::ITexture* BoundEnvironment = nullptr;
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> SkyPipelines;
	std::vector<FGpuEnvironment> Environments;
	uint32 ShadowMapSize = 2048;
	/** A layer for each cascade. */
	nvrhi::TextureHandle ShadowMap;
	std::array<nvrhi::FramebufferHandle, MaxShadowCascades> ShadowFramebuffers;
	nvrhi::SamplerHandle ShadowSampler;
	FAmbientOcclusionSettings AmbientOcclusion;
	nvrhi::TextureHandle OcclusionTexture;	   // final, blurred visibility sampled by the mesh shader
	nvrhi::TextureHandle OcclusionTempTexture; // ping pong target for the blur
	nvrhi::FramebufferHandle OcclusionFramebuffer;
	nvrhi::FramebufferHandle OcclusionTempFramebuffer;
	nvrhi::ShaderHandle SSAOPixelShader;
	nvrhi::ShaderHandle SSAOBlurPixelShader;
	nvrhi::BindingLayoutHandle SSAOBindingLayout;
	nvrhi::BindingLayoutHandle SSAOBlurBindingLayout;
	nvrhi::BindingSetHandle SSAOBindingSet;
	nvrhi::BindingSetHandle BlurHorizontalBindingSet;
	nvrhi::BindingSetHandle BlurVerticalBindingSet;
	nvrhi::GraphicsPipelineHandle SSAOPipeline;
	nvrhi::GraphicsPipelineHandle SSAOBlurPipeline;
	nvrhi::ITexture* OcclusionDepthSource = nullptr;
	std::vector<FGpuMesh> Meshes;
	std::unique_ptr<FMaterialLibrary> Materials;
	double Time = 0.0;
	glm::vec3 AmbientColor{0.08f};
	// Picking: one pixel of ids (index in Objects plus one; 0 is nothing) with its own depth.
	nvrhi::ShaderHandle PickPixelShader;
	nvrhi::TextureHandle PickTarget;
	nvrhi::TextureHandle PickDepth;
	nvrhi::FramebufferHandle PickFramebuffer;
	// Outlines: the outlined meshes' coverage, then a fullscreen edge pass.
	nvrhi::ShaderHandle OutlineMaskPixelShader;
	nvrhi::ShaderHandle OutlinePixelShader;
	nvrhi::TextureHandle OutlineMask;
	nvrhi::FramebufferHandle OutlineMaskFramebuffer;
	nvrhi::BindingLayoutHandle OutlineBindingLayout;
	nvrhi::BindingSetHandle OutlineBindingSet;
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> OutlinePipelines;
	// The meshes of the image that is being drawn, kept for their memory.
	std::vector<FMeshDraw> Draws;
	/** Of particles that are meshes: one for each system. Draws point to them. */
	std::deque<FMeshRendererComponent> ParticleMaterials;
	/** The same for landscapes: what passes that know of no ground ask of a mesh. */
	std::deque<FMeshRendererComponent> LandscapeMaterials;
	std::vector<uint32> DrawOrder;
	std::vector<FObjectData> Objects;
	std::vector<uint32> Instances;
	bool bLoggedTooManyObjects = false;
	bool bOcclusionCulling = true;
	FOcclusionBuffer Occlusion;
	FRenderStats Stats;
	std::unique_ptr<FLocalLighting> LocalLighting;
	std::unique_ptr<FMeshSkinner> Skinner;
	std::unique_ptr<FWidgetRenderer> WidgetRenderer;
	FLandscapeLibrary Landscapes;
	/** Null until a scene has a landscape. */
	std::unique_ptr<FLandscapeRenderer> LandscapeRenderer;
	/** Null until a scene has a particle system. */
	std::unique_ptr<FParticleRenderer> ParticleRenderer;
	/** Null until a view has an overlay. */
	std::unique_ptr<FOverlayRenderer> OverlayRenderer;
};
