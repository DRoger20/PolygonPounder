#pragma once

#include "Core/Components.h"
#include "Core/Entity.h"
#include "Core/Landscape.h"
#include "Graphics/GpuMesh.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

/** A tile of a landscape as the renderer's passes draw it. */
struct FLandscapeTileDraw
{
	const FGpuMesh* Mesh = nullptr;
	/** Binding set 2 of the colour pass: what the ground is made of where, and its normals. */
	nvrhi::IBindingSet* TileSet = nullptr;
	/** From the tile's space to the landscape's. */
	glm::vec3 Offset{0.0f};
};

/**
 * Gives FRenderer the landscapes of a scene as meshes, one for each tile, so that all passes draw ground as they draw
 * anything else, and has the shader of the colour pass. A tile's buffers and images are written again only when
 * it is another one (FLandscape shares those that are not). FRenderer owns one.
 */
class FLandscapeRenderer
{
public:
	/** Returns nullptr (after logging) if the shader or the layouts cannot be created. */
	static std::unique_ptr<FLandscapeRenderer> Create(FRenderDevice& Device);

	FLandscapeRenderer(const FLandscapeRenderer&) = delete;
	FLandscapeRenderer& operator=(const FLandscapeRenderer&) = delete;

	/** Of the colour pass: the pixel shader and the layouts of set 1, the layers' look, and of set 2. */
	nvrhi::IShader* GetPixelShader() const { return PixelShader; }
	nvrhi::IBindingLayout* GetLookLayout() const { return LookLayout; }
	nvrhi::IBindingLayout* GetTileLayout() const { return TileLayout; }

	/**
	 * For each image, first Begin, then Prepare and PrepareLook for each of its landscapes, then End. That sends what
	 * is new to the GPU, and forgets what the image does not have.
	 */
	void Begin();
	void End();

	/** A landscape's tiles, which stay until End of the next image. None if they cannot be made. */
	const std::vector<FLandscapeTileDraw>& Prepare(FLandscapeId Id, const std::shared_ptr<const FLandscape>& Landscape);

	/** Finds a texture by its id, or what stands in for one that is not there. */
	using FTextureSource = std::function<nvrhi::ITexture*(FTextureId Id, bool bNormalMap)>;

	/** Binding set 1 of the colour pass for an entity's layers, or nullptr if it cannot be made. */
	nvrhi::IBindingSet*
	PrepareLook(FEntity Entity, const FLandscapeComponent& Component, const FTextureSource& Textures);

private:
	struct FTile
	{
		std::shared_ptr<const FLandscapeTile> Source;
		FGpuMesh Mesh;
		nvrhi::TextureHandle Normals;
		nvrhi::TextureHandle Layers;
		nvrhi::BufferHandle Constants;
		nvrhi::BindingSetHandle Set;
	};

	struct FGround
	{
		std::shared_ptr<const FLandscape> Source;
		/** Rows along X. They stay where they are, since draws point to their meshes. */
		std::vector<std::unique_ptr<FTile>> Tiles;
		std::vector<FLandscapeTileDraw> Draws;
		bool bUsed = false;
	};

	/** Must match FLookConstants in Landscape.frag. */
	struct FLookConstants
	{
		std::array<glm::vec4, NumLandscapeLayers> Colors;
		glm::vec4 TexturesPerMetre{1.0f};

		bool operator==(const FLookConstants&) const = default;
	};

	using FLookTextures = std::array<nvrhi::ITexture*, 2 * NumLandscapeLayers>;

	struct FLook
	{
		FLookConstants Values;
		FLookTextures Textures{};
		nvrhi::BufferHandle Constants;
		nvrhi::BindingSetHandle Set;
		bool bUsed = false;
	};

	explicit FLandscapeRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

	bool Initialize();
	/** Opened by the first who has something to send since Begin. */
	nvrhi::ICommandList& GetUploads();
	nvrhi::BufferHandle CreateBuffer(size_t Size, nvrhi::ResourceStates State, const char* DebugName);
	bool CreateTile(const FLandscapeSize& Size, const glm::vec2& Origin, FTile& Tile);
	void UploadTile(const FLandscapeSize& Size, FTile& Tile);

	FRenderDevice& Device;
	nvrhi::CommandListHandle Uploads;
	bool bUploadsAreOpen = false;
	nvrhi::ShaderHandle PixelShader;
	nvrhi::BindingLayoutHandle LookLayout;
	nvrhi::BindingLayoutHandle TileLayout;
	nvrhi::SamplerHandle LayerSampler;
	nvrhi::SamplerHandle TileSampler;
	/** The triangles of all tiles, made with the first. */
	nvrhi::BufferHandle IndexBuffer;
	std::unordered_map<FLandscapeId, FGround> Grounds;
	std::unordered_map<FEntity, FLook> Looks;
};
